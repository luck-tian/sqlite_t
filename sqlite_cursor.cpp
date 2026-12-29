#include "database_handler.h"

#include <chrono>
#include <thread>

namespace zol::sqlite {

sqlite3_cursor::sqlite3_cursor(sqlite3_prepared_statement&& stmt) noexcept
    : owned_stmt_(std::move(stmt)), stmt_ref_(&*owned_stmt_) {}

sqlite3_cursor::sqlite3_cursor(sqlite3_prepared_statement& borrowed_stmt) noexcept
    : owned_stmt_(std::nullopt), stmt_ref_(&borrowed_stmt) {}

sqlite3_stmt* sqlite3_cursor::active_stmt() const noexcept {
    if (owned_stmt_.has_value()) {
        return owned_stmt_->native_handle();
    }
    return stmt_ref_ ? stmt_ref_->native_handle() : nullptr;
}

bool sqlite3_cursor::next() {
    sqlite3_prepared_statement* target = owned_stmt_.has_value() ? &*owned_stmt_ : stmt_ref_;
    if (!target || !*target) {
        has_row_ = false;
        return false;
    }

    step_status st = target->step();
    if (st == step_status::busy) {
        for (int attempt = 0; attempt < 5 && st == step_status::busy; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            st = target->step();
        }
    }

    if (st == step_status::error) {
        has_row_ = false;
        sqlite3* db = sqlite3_db_handle(target->native_handle());
        const int rc = db ? sqlite3_errcode(db) : SQLITE_ERROR;
        const char* msg = db ? sqlite3_errmsg(db) : "cursor step failed";
        throw sqlite_error(rc, msg ? msg : "cursor step failed");
    }

    has_row_ = (st == step_status::row);
    return has_row_;
}

int sqlite3_cursor::column_count() const noexcept {
    sqlite3_stmt* s = active_stmt();
    return s ? sqlite3_column_count(s) : 0;
}

int sqlite3_cursor::column_type(int col) const noexcept {
    sqlite3_stmt* s = active_stmt();
    return (has_row_ && s) ? sqlite3_column_type(s, col) : SQLITE_NULL;
}

bool sqlite3_cursor::is_null(int col) const noexcept {
    return column_type(col) == SQLITE_NULL;
}

int sqlite3_cursor::int_value(int col) const noexcept {
    sqlite3_stmt* s = active_stmt();
    if (!has_row_ || !s || sqlite3_column_type(s, col) == SQLITE_NULL) {
        return 0;
    }
    return sqlite3_column_int(s, col);
}

std::int64_t sqlite3_cursor::int64_value(int col) const noexcept {
    sqlite3_stmt* s = active_stmt();
    if (!has_row_ || !s || sqlite3_column_type(s, col) == SQLITE_NULL) {
        return 0;
    }
    return static_cast<std::int64_t>(sqlite3_column_int64(s, col));
}

double sqlite3_cursor::double_value(int col) const noexcept {
    sqlite3_stmt* s = active_stmt();
    if (!has_row_ || !s || sqlite3_column_type(s, col) == SQLITE_NULL) {
        return 0.0;
    }
    return sqlite3_column_double(s, col);
}

std::string_view sqlite3_cursor::text_view(int col) const noexcept {
    sqlite3_stmt* s = active_stmt();
    if (!has_row_ || !s || sqlite3_column_type(s, col) == SQLITE_NULL) {
        return {};
    }
    const unsigned char* txt = sqlite3_column_text(s, col);
    const int byte_len = sqlite3_column_bytes(s, col);
    if (!txt || byte_len <= 0) {
        return {};
    }
    return std::string_view(reinterpret_cast<const char*>(txt), static_cast<std::size_t>(byte_len));
}

std::string sqlite3_cursor::string_value(int col) const {
    return std::string(text_view(col));
}

std::span<const std::uint8_t> sqlite3_cursor::blob_span(int col) const noexcept {
    sqlite3_stmt* s = active_stmt();
    if (!has_row_ || !s || sqlite3_column_type(s, col) == SQLITE_NULL) {
        return {};
    }
    const void* raw = sqlite3_column_blob(s, col);
    const int byte_len = sqlite3_column_bytes(s, col);
    if (!raw || byte_len <= 0) {
        return {};
    }
    return std::span<const std::uint8_t>(
        static_cast<const std::uint8_t*>(raw),
        static_cast<std::size_t>(byte_len)
    );
}

std::optional<std::int64_t> sqlite3_cursor::optional_int64(int col) const noexcept {
    if (is_null(col)) {
        return std::nullopt;
    }
    return int64_value(col);
}

std::optional<double> sqlite3_cursor::optional_double(int col) const noexcept {
    if (is_null(col)) {
        return std::nullopt;
    }
    return double_value(col);
}

std::optional<std::string> sqlite3_cursor::optional_string(int col) const {
    if (is_null(col)) {
        return std::nullopt;
    }
    return string_value(col);
}

} // namespace zol::sqlite
