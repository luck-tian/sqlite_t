#include "../database_handler.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace std::string_view_literals;
using zol::sqlite::sqlite3_database;
using zol::sqlite::sqlite3_prepared_statement;
using zol::sqlite::sqlite_error;

#define CHECK(expr)                                                               \
    do {                                                                          \
        if (!(expr)) {                                                            \
            std::cerr << "[FAIL] Check failed at line " << __LINE__ << ": "       \
                      << #expr << '\n';                                           \
            std::abort();                                                         \
        }                                                                         \
    } while (false)

namespace {

void test_concepts_binding_and_zero_copy_views() {
    sqlite3_database db(":memory:");
    CHECK(!db.table_exists("ledger_events"));

    db.execute(R"(
        CREATE TABLE ledger_events (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            account_key TEXT NOT NULL,
            amount_cents INTEGER NOT NULL,
            ratio       REAL NOT NULL,
            active      INTEGER NOT NULL,
            note        TEXT NULL,
            payload     BLOB NOT NULL
        );
        CREATE INDEX idx_ledger_account ON ledger_events(account_key);
    )");
    CHECK(db.table_exists("ledger_events"));

    const std::vector<std::uint8_t> raw_blob{0xDE, 0xAD, 0xBE, 0xEF, 0x42};
    const std::optional<std::string> null_note = std::nullopt;
    const std::optional<std::string> some_note = std::string("settled");

    db.execute_params(
        "INSERT INTO ledger_events (account_key, amount_cents, ratio, active, note, payload) VALUES (?, ?, ?, ?, ?, ?);",
        "acct:alpha"sv,
        std::int64_t{125000},
        0.985,
        true,
        null_note,
        std::span<const std::uint8_t>{raw_blob}
    );

    db.execute_params(
        "INSERT INTO ledger_events (account_key, amount_cents, ratio, active, note, payload) VALUES (?, ?, ?, ?, ?, ?);",
        "acct:beta",
        4200,
        1.25,
        false,
        some_note,
        std::span<const std::uint8_t>{raw_blob}
    );

    auto cur = db.query(
        "SELECT account_key, amount_cents, ratio, active, note, payload FROM ledger_events ORDER BY id ASC;"
    );

    CHECK(cur.next());
    CHECK(cur.text_view(0) == "acct:alpha");
    CHECK(cur.int64_value(1) == 125000);
    CHECK(cur.double_value(2) > 0.98 && cur.double_value(2) < 0.99);
    CHECK(cur.int_value(3) == 1);
    CHECK(cur.is_null(4));
    CHECK(!cur.optional_string(4).has_value());

    const auto span0 = cur.blob_span(5);
    CHECK(span0.size() == raw_blob.size());
    CHECK(std::equal(span0.begin(), span0.end(), raw_blob.begin()));

    CHECK(cur.next());
    CHECK(cur.text_view(0) == "acct:beta");
    CHECK(cur.optional_string(4).value() == "settled");
    CHECK(!cur.next());

    const auto plan = db.explain_query_plan(
        "SELECT amount_cents FROM ledger_events WHERE account_key = ?;",
        [](sqlite3_prepared_statement& st) { st.bind_text(1, "acct:alpha"); }
    );
    CHECK(!plan.empty());
}

void test_raii_transaction_commit_and_auto_rollback() {
    const auto tmp_db_path =
        std::filesystem::temp_directory_path() / "sqlite_t_cpp20_tx_test.db";
    std::filesystem::remove(tmp_db_path);

    {
        sqlite3_database db(tmp_db_path.string());
        db.enable_wal_mode();
        db.execute("CREATE TABLE kv (k TEXT PRIMARY KEY, v INTEGER NOT NULL);");

        // 1. Committed batch transaction
        {
            auto tx = db.transaction();
            sqlite3_prepared_statement stmt(db, "INSERT INTO kv (k, v) VALUES (?, ?);");
            for (int i = 0; i < 250; ++i) {
                stmt.bind_all(std::string("key:") + std::to_string(i), i * 10);
                stmt.step_done();
            }
            tx.commit();
        }

        auto count_after_commit = db.query_scalar_int64("SELECT COUNT(*) FROM kv;");
        CHECK(count_after_commit.value_or(0) == 250);

        // 2. Scope-exit automatic rollback when .commit() is NOT called
        {
            auto tx = db.transaction();
            db.execute_params("INSERT INTO kv (k, v) VALUES (?, ?);", "uncommitted:1", 999);
            db.execute_params("INSERT INTO kv (k, v) VALUES (?, ?);", "uncommitted:2", 1000);
            // `tx` leaves scope without `tx.commit()` -> must auto-rollback!
        }

        CHECK(!db.in_transaction());
        auto count_after_rollback = db.query_scalar_int64("SELECT COUNT(*) FROM kv;");
        CHECK(count_after_rollback.value_or(0) == 250);

        // 3. Move semantics verification
        sqlite3_database moved_db = std::move(db);
        CHECK(!static_cast<bool>(db));
        CHECK(static_cast<bool>(moved_db));
        CHECK(moved_db.query_scalar_int64("SELECT COUNT(*) FROM kv;").value() == 250);
    }

    std::error_code ec;
    std::filesystem::remove(tmp_db_path, ec);
    std::filesystem::remove(std::filesystem::path(tmp_db_path.string() + "-wal"), ec);
    std::filesystem::remove(std::filesystem::path(tmp_db_path.string() + "-shm"), ec);
}

} // namespace

int main() {
    test_concepts_binding_and_zero_copy_views();
    test_raii_transaction_commit_and_auto_rollback();
    std::cout << "[PASS] sqlite_t Modern C++20 test suite (concepts, zero-copy span/string_view, RAII ACID transactions)\n";
    return 0;
}
