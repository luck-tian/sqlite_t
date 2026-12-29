#include "database_handler.h"

#include <filesystem>

namespace zol::sqlite {

transaction_guard::transaction_guard(sqlite3_database& db) : db_(&db), active_(true) {
    db_->begin_transaction();
}

transaction_guard::~transaction_guard() noexcept {
    if (active_ && db_) {
        db_->rollback_transaction();
    }
}

transaction_guard::transaction_guard(transaction_guard&& other) noexcept
    : db_(std::exchange(other.db_, nullptr)),
      active_(std::exchange(other.active_, false)) {}

transaction_guard& transaction_guard::operator=(transaction_guard&& other) noexcept {
    if (this != &other) {
        if (active_ && db_) {
            db_->rollback_transaction();
        }
        db_ = std::exchange(other.db_, nullptr);
        active_ = std::exchange(other.active_, false);
    }
    return *this;
}

void transaction_guard::commit() {
    if (!active_ || !db_) {
        throw sqlite_error(SQLITE_MISUSE, "Transaction is no longer active");
    }
    db_->commit_transaction();
    active_ = false;
}

void transaction_guard::rollback() noexcept {
    if (active_ && db_) {
        db_->rollback_transaction();
        active_ = false;
    }
}

// ============================================================================
// sqlite3_database
// ============================================================================
sqlite3_database::sqlite3_database(std::string_view file_path, int busy_timeout_ms) {
    const std::string path_str(file_path);
    if (path_str != ":memory:" && !path_str.starts_with("file:")) {
        const std::filesystem::path fs_path(path_str);
        if (fs_path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(fs_path.parent_path(), ec);
        }
    }

    const int rc = sqlite3_open_v2(
        path_str.c_str(),
        &handle_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
        nullptr
    );
    if (rc != SQLITE_OK) {
        const std::string msg = handle_ ? sqlite3_errmsg(handle_) : "sqlite3_open_v2 failed";
        if (handle_) {
            sqlite3_close_v2(handle_);
            handle_ = nullptr;
        }
        throw sqlite_error(rc, msg);
    }

    is_open_ = true;
    if (busy_timeout_ms > 0) {
        sqlite3_busy_timeout(handle_, busy_timeout_ms);
    }
}

sqlite3_database::~sqlite3_database() noexcept {
    close();
}

sqlite3_database::sqlite3_database(sqlite3_database&& other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)),
      is_open_(std::exchange(other.is_open_, false)),
      in_transaction_(std::exchange(other.in_transaction_, false)) {}

sqlite3_database& sqlite3_database::operator=(sqlite3_database&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = std::exchange(other.handle_, nullptr);
        is_open_ = std::exchange(other.is_open_, false);
        in_transaction_ = std::exchange(other.in_transaction_, false);
    }
    return *this;
}

void sqlite3_database::enable_wal_mode() {
    execute("PRAGMA journal_mode = WAL;");
    execute("PRAGMA synchronous = NORMAL;");
    execute("PRAGMA foreign_keys = ON;");
}

void sqlite3_database::execute(std::string_view sql) {
    if (!*this) {
        throw sqlite_error(SQLITE_MISUSE, "SQLite database is closed");
    }
    char* err_msg = nullptr;
    const std::string owned_sql(sql);
    const int rc = sqlite3_exec(handle_, owned_sql.c_str(), nullptr, nullptr, &err_msg);
    if (rc != SQLITE_OK) {
        const std::string msg = err_msg ? err_msg : "sqlite3_exec failed";
        if (err_msg) {
            sqlite3_free(err_msg);
        }
        throw sqlite_error(rc, msg);
    }
}

std::optional<std::int64_t> sqlite3_database::query_scalar_int64(
    std::string_view sql,
    bind_value binder
) {
    sqlite3_prepared_statement stmt(*this, sql);
    if (binder) {
        binder(stmt);
    }
    sqlite3_cursor cur(std::move(stmt));
    if (!cur.next()) {
        return std::nullopt;
    }
    return cur.optional_int64(0);
}

bool sqlite3_database::table_exists(std::string_view table_name) {
    auto cur = query(
        "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ? LIMIT 1;",
        table_name
    );
    return cur.next();
}

std::vector<std::string> sqlite3_database::explain_query_plan(
    std::string_view sql,
    bind_value binder
) {
    std::string explain_sql = "EXPLAIN QUERY PLAN ";
    explain_sql.append(sql);

    sqlite3_prepared_statement stmt(*this, explain_sql);
    if (binder) {
        binder(stmt);
    }
    sqlite3_cursor cur(std::move(stmt));
    std::vector<std::string> lines;
    while (cur.next()) {
        const int cols = cur.column_count();
        if (cols >= 4) {
            lines.emplace_back(cur.string_value(3));
        } else if (cols > 0) {
            lines.emplace_back(cur.string_value(cols - 1));
        }
    }
    return lines;
}

transaction_guard sqlite3_database::transaction() {
    return transaction_guard(*this);
}

void sqlite3_database::begin_transaction() {
    if (in_transaction_) {
        throw sqlite_error(SQLITE_MISUSE, "Nested begin_transaction() is not allowed");
    }
    execute("BEGIN IMMEDIATE TRANSACTION;");
    in_transaction_ = true;
}

void sqlite3_database::commit_transaction() {
    if (!in_transaction_) {
        throw sqlite_error(SQLITE_MISUSE, "commit_transaction() called without active transaction");
    }
    execute("COMMIT;");
    in_transaction_ = false;
}

void sqlite3_database::rollback_transaction() noexcept {
    if (!in_transaction_ || !*this) {
        return;
    }
    sqlite3_exec(handle_, "ROLLBACK;", nullptr, nullptr, nullptr);
    in_transaction_ = false;
}

std::int64_t sqlite3_database::last_insert_rowid() const noexcept {
    return handle_ ? static_cast<std::int64_t>(sqlite3_last_insert_rowid(handle_)) : 0;
}

int sqlite3_database::changes() const noexcept {
    return handle_ ? sqlite3_changes(handle_) : 0;
}

void sqlite3_database::close() noexcept {
    if (handle_ && is_open_) {
        if (in_transaction_) {
            rollback_transaction();
        }
        sqlite3_close_v2(handle_);
    }
    handle_ = nullptr;
    is_open_ = false;
}

} // namespace zol::sqlite
