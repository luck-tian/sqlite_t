#include "database_handler.h"

#include <climits>

namespace zol::sqlite {

sqlite3_prepared_statement::sqlite3_prepared_statement(sqlite3_database& db, std::string_view sql) {
    if (!db) {
        throw sqlite_error(SQLITE_MISUSE, "Cannot prepare statement on closed SQLite database");
    }
    if (sql.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw sqlite_error(SQLITE_TOOBIG, "SQL statement exceeds maximum byte length");
    }

    sqlite3_stmt* stmt = nullptr;
    const int rc = sqlite3_prepare_v2(
        db.native_handle(),
        sql.data(),
        static_cast<int>(sql.size()),
        &stmt,
        nullptr
    );
    if (rc != SQLITE_OK) {
        const char* msg = sqlite3_errmsg(db.native_handle());
        throw sqlite_error(rc, std::string("sqlite3_prepare_v2 failed: ") + (msg ? msg : "unknown"));
    }
    handle_ = stmt;
}

sqlite3_prepared_statement::~sqlite3_prepared_statement() noexcept {
    finalize();
}

sqlite3_prepared_statement::sqlite3_prepared_statement(
    sqlite3_prepared_statement&& other
) noexcept
    : handle_(std::exchange(other.handle_, nullptr)),
      is_finalized_(std::exchange(other.is_finalized_, true)) {}

sqlite3_prepared_statement& sqlite3_prepared_statement::operator=(
    sqlite3_prepared_statement&& other
) noexcept {
    if (this != &other) {
        finalize();
        handle_ = std::exchange(other.handle_, nullptr);
        is_finalized_ = std::exchange(other.is_finalized_, true);
    }
    return *this;
}

int sqlite3_prepared_statement::bind_null(int index) noexcept {
    return handle_ ? sqlite3_bind_null(handle_, index) : SQLITE_MISUSE;
}

int sqlite3_prepared_statement::bind_bool(int index, bool value) noexcept {
    return handle_ ? sqlite3_bind_int(handle_, index, value ? 1 : 0) : SQLITE_MISUSE;
}

int sqlite3_prepared_statement::bind_int(int index, int value) noexcept {
    return handle_ ? sqlite3_bind_int(handle_, index, value) : SQLITE_MISUSE;
}

int sqlite3_prepared_statement::bind_int64(int index, std::int64_t value) noexcept {
    return handle_
               ? sqlite3_bind_int64(handle_, index, static_cast<sqlite3_int64>(value))
               : SQLITE_MISUSE;
}

int sqlite3_prepared_statement::bind_double(int index, double value) noexcept {
    return handle_ ? sqlite3_bind_double(handle_, index, value) : SQLITE_MISUSE;
}

int sqlite3_prepared_statement::bind_text(int index, std::string_view value) noexcept {
    if (!handle_) {
        return SQLITE_MISUSE;
    }
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return SQLITE_TOOBIG;
    }
    return sqlite3_bind_text(
        handle_,
        index,
        value.empty() ? "" : value.data(),
        static_cast<int>(value.size()),
        SQLITE_TRANSIENT
    );
}

int sqlite3_prepared_statement::bind_blob(
    int index,
    std::span<const std::uint8_t> bytes
) noexcept {
    if (!handle_) {
        return SQLITE_MISUSE;
    }
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return SQLITE_TOOBIG;
    }
    static constexpr std::uint8_t kEmptyByte = 0;
    return sqlite3_bind_blob(
        handle_,
        index,
        bytes.empty() ? static_cast<const void*>(&kEmptyByte) : bytes.data(),
        static_cast<int>(bytes.size()),
        SQLITE_TRANSIENT
    );
}

int sqlite3_prepared_statement::bind_blob(
    int index,
    std::span<const std::byte> bytes
) noexcept {
    return bind_blob(
        index,
        std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(bytes.data()),
            bytes.size()
        )
    );
}

step_status sqlite3_prepared_statement::step() noexcept {
    if (!handle_ || is_finalized_) {
        return step_status::error;
    }
    const int rc = sqlite3_step(handle_);
    if (rc == SQLITE_ROW) {
        return step_status::row;
    }
    if (rc == SQLITE_DONE) {
        return step_status::done;
    }
    if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) {
        return step_status::busy;
    }
    return step_status::error;
}

void sqlite3_prepared_statement::step_done() {
    if (!handle_ || is_finalized_) {
        throw sqlite_error(SQLITE_MISUSE, "Cannot step finalized SQLite statement");
    }
    const int rc = sqlite3_step(handle_);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        sqlite3* db = sqlite3_db_handle(handle_);
        const char* msg = db ? sqlite3_errmsg(db) : "sqlite3_step failed";
        throw sqlite_error(rc, msg ? msg : "sqlite3_step failed");
    }
}

void sqlite3_prepared_statement::reset() noexcept {
    if (handle_ && !is_finalized_) {
        sqlite3_reset(handle_);
        sqlite3_clear_bindings(handle_);
    }
}

void sqlite3_prepared_statement::finalize() noexcept {
    if (handle_ && !is_finalized_) {
        sqlite3_finalize(handle_);
    }
    handle_ = nullptr;
    is_finalized_ = true;
}

} // namespace zol::sqlite
