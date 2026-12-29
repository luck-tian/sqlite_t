#include "database_handler.h"

#include <limits>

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
