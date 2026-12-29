#ifndef ZOL_SQLITE_DATABASE_HANDLER_H_
#define ZOL_SQLITE_DATABASE_HANDLER_H_

#include "sqlite3.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace zol::sqlite {

class sqlite3_cursor;
class sqlite3_prepared_statement;
class sqlite3_database;

using bind_value = std::function<void(sqlite3_prepared_statement&)>;

/// Structured SQLite exception carrying the native extended error code.
class sqlite_error : public std::runtime_error {
public:
    sqlite_error(int code, const std::string& message)
        : std::runtime_error(message), code_(code) {}

    [[nodiscard]] int code() const noexcept { return code_; }

private:
    int code_;
};

// ============================================================================
// C++20 Concepts for Compile-Time Safe SQL Parameter Binding
// ============================================================================
template <typename T>
concept SqlIntegral = std::integral<std::remove_cvref_t<T>> &&
                      !std::same_as<std::remove_cvref_t<T>, bool>;

template <typename T>
concept SqlBoolean = std::same_as<std::remove_cvref_t<T>, bool>;

template <typename T>
concept SqlFloating = std::floating_point<std::remove_cvref_t<T>>;

template <typename T>
concept SqlText = std::convertible_to<T, std::string_view> &&
                  !std::same_as<std::remove_cvref_t<T>, std::nullptr_t>;

template <typename T>
concept SqlBlobSpan =
    std::convertible_to<T, std::span<const std::uint8_t>> ||
    std::convertible_to<T, std::span<const std::byte>>;

template <typename T>
concept SqlScalarParam =
    std::same_as<std::remove_cvref_t<T>, std::nullptr_t> ||
    std::same_as<std::remove_cvref_t<T>, std::nullopt_t> ||
    SqlBoolean<T> || SqlIntegral<T> || SqlFloating<T> || SqlText<T> || SqlBlobSpan<T>;

template <typename T>
struct is_optional_sql_scalar : std::false_type {};

template <SqlScalarParam U>
struct is_optional_sql_scalar<std::optional<U>> : std::true_type {};

template <typename T>
concept SqlBindableParam =
    SqlScalarParam<T> || is_optional_sql_scalar<std::remove_cvref_t<T>>::value;

enum class step_status {
    row,
    done,
    busy,
    error
};

// ============================================================================
// RAII Prepared Statement (Move-Only, Deterministic sqlite3_finalize)
// ============================================================================
class sqlite3_prepared_statement {
public:
    sqlite3_prepared_statement(sqlite3_database& db, std::string_view sql);
    ~sqlite3_prepared_statement() noexcept;

    sqlite3_prepared_statement(const sqlite3_prepared_statement&) = delete;
    sqlite3_prepared_statement& operator=(const sqlite3_prepared_statement&) = delete;

    sqlite3_prepared_statement(sqlite3_prepared_statement&& other) noexcept;
    sqlite3_prepared_statement& operator=(sqlite3_prepared_statement&& other) noexcept;

    [[nodiscard]] explicit operator bool() const noexcept {
        return handle_ != nullptr && !is_finalized_;
    }

    [[nodiscard]] sqlite3_stmt* native_handle() const noexcept { return handle_; }

    int bind_null(int index = 1) noexcept;
    int bind_bool(int index, bool value) noexcept;
    int bind_int(int index, int value) noexcept;
    int bind_int64(int index, std::int64_t value) noexcept;
    int bind_double(int index, double value) noexcept;
    int bind_text(int index, std::string_view value) noexcept;
    int bind_blob(int index, std::span<const std::uint8_t> bytes) noexcept;
    int bind_blob(int index, std::span<const std::byte> bytes) noexcept;

    // C++20 Concept-Constrained Single Parameter Dispatch (1-based SQLite index)
    int bind_one(int index, std::nullptr_t) noexcept { return bind_null(index); }
    int bind_one(int index, std::nullopt_t) noexcept { return bind_null(index); }

    template <SqlBoolean B>
    int bind_one(int index, B value) noexcept {
        return bind_bool(index, value);
    }

    template <SqlIntegral I>
    int bind_one(int index, I value) noexcept {
        if constexpr (sizeof(std::remove_cvref_t<I>) <= sizeof(int) && std::is_signed_v<I>) {
            return bind_int(index, static_cast<int>(value));
        } else {
            return bind_int64(index, static_cast<std::int64_t>(value));
        }
    }

    template <SqlFloating F>
    int bind_one(int index, F value) noexcept {
        return bind_double(index, static_cast<double>(value));
    }

    template <SqlText S>
    int bind_one(int index, S&& text) noexcept {
        return bind_text(index, std::string_view{std::forward<S>(text)});
    }

    template <SqlBlobSpan B>
    int bind_one(int index, const B& blob) noexcept {
        if constexpr (std::convertible_to<B, std::span<const std::uint8_t>>) {
            return bind_blob(index, std::span<const std::uint8_t>{blob});
        } else {
            return bind_blob(index, std::span<const std::byte>{blob});
        }
    }

    template <typename T>
    int bind_one(int index, const std::optional<T>& opt) noexcept {
        return opt.has_value() ? bind_one(index, *opt) : bind_null(index);
    }

    /// Binds all positional `?` parameters (`1..=N`) in a single zero-overhead fold expression.
    template <SqlBindableParam... Args>
    void bind_all(Args&&... args) {
        reset();
        int idx = 1;
        int err = SQLITE_OK;
        ((err = (err == SQLITE_OK ? bind_one(idx++, std::forward<Args>(args)) : err)), ...);
        if (err != SQLITE_OK) {
            throw sqlite_error(err, "SQLite parameter bind_all failed");
        }
    }

    [[nodiscard]] step_status step() noexcept;
    void step_done();
    void reset() noexcept;
    void finalize() noexcept;

private:
    sqlite3_stmt* handle_{nullptr};
    bool is_finalized_{false};
};

// ============================================================================
// Zero-Copy Row Cursor Wrapping a Prepared Statement
// ============================================================================
class sqlite3_cursor {
public:
    explicit sqlite3_cursor(sqlite3_prepared_statement&& stmt) noexcept;
    explicit sqlite3_cursor(sqlite3_prepared_statement& borrowed_stmt) noexcept;
    ~sqlite3_cursor() noexcept = default;

    sqlite3_cursor(const sqlite3_cursor&) = delete;
    sqlite3_cursor& operator=(const sqlite3_cursor&) = delete;
    sqlite3_cursor(sqlite3_cursor&&) noexcept = default;
    sqlite3_cursor& operator=(sqlite3_cursor&&) noexcept = default;

    [[nodiscard]] explicit operator bool() const noexcept { return has_row_; }
    [[nodiscard]] bool next();

    [[nodiscard]] int column_count() const noexcept;
    [[nodiscard]] int column_type(int col) const noexcept;
    [[nodiscard]] bool is_null(int col) const noexcept;

    [[nodiscard]] int int_value(int col) const noexcept;
    [[nodiscard]] std::int64_t int64_value(int col) const noexcept;
    [[nodiscard]] double double_value(int col) const noexcept;

    /// Zero-copy `std::string_view` over SQLite's internal UTF-8 column buffer.
    [[nodiscard]] std::string_view text_view(int col) const noexcept;
    [[nodiscard]] std::string string_value(int col) const;

    /// Zero-copy `std::span<const std::uint8_t>` over SQLite's internal BLOB buffer.
    [[nodiscard]] std::span<const std::uint8_t> blob_span(int col) const noexcept;

    [[nodiscard]] std::optional<std::int64_t> optional_int64(int col) const noexcept;
    [[nodiscard]] std::optional<double> optional_double(int col) const noexcept;
    [[nodiscard]] std::optional<std::string> optional_string(int col) const;

private:
    [[nodiscard]] sqlite3_stmt* active_stmt() const noexcept;

    std::optional<sqlite3_prepared_statement> owned_stmt_;
    sqlite3_prepared_statement* stmt_ref_{nullptr};
    bool has_row_{false};
};

// ============================================================================
// Exception-Safe ACID Transaction Guard (Auto-Rollback on Scope Exit)
// ============================================================================
class transaction_guard {
public:
    explicit transaction_guard(sqlite3_database& db);
    ~transaction_guard() noexcept;

    transaction_guard(const transaction_guard&) = delete;
    transaction_guard& operator=(const transaction_guard&) = delete;

    transaction_guard(transaction_guard&& other) noexcept;
    transaction_guard& operator=(transaction_guard&& other) noexcept;

    void commit();
    void rollback() noexcept;

private:
    sqlite3_database* db_{nullptr};
    bool active_{false};
};

// ============================================================================
// RAII SQLite3 Database Connection
// ============================================================================
class sqlite3_database {
public:
    explicit sqlite3_database(std::string_view file_path, int busy_timeout_ms = 3000);
    ~sqlite3_database() noexcept;

    sqlite3_database(const sqlite3_database&) = delete;
    sqlite3_database& operator=(const sqlite3_database&) = delete;

    sqlite3_database(sqlite3_database&& other) noexcept;
    sqlite3_database& operator=(sqlite3_database&& other) noexcept;

    [[nodiscard]] explicit operator bool() const noexcept {
        return handle_ != nullptr && is_open_;
    }

    [[nodiscard]] sqlite3* native_handle() const noexcept { return handle_; }

    void enable_wal_mode();
    void execute(std::string_view sql);

    template <typename... Args>
    void execute_params(std::string_view sql, Args&&... args) {
        sqlite3_prepared_statement stmt(*this, sql);
        stmt.bind_all(std::forward<Args>(args)...);
        stmt.step_done();
    }

    template <typename... Args>
    [[nodiscard]] sqlite3_cursor query(std::string_view sql, Args&&... args) {
        sqlite3_prepared_statement stmt(*this, sql);
        if constexpr (sizeof...(Args) > 0) {
            stmt.bind_all(std::forward<Args>(args)...);
        }
        return sqlite3_cursor(std::move(stmt));
    }

    [[nodiscard]] std::optional<std::int64_t> query_scalar_int64(
        std::string_view sql,
        bind_value binder = nullptr
    );

    [[nodiscard]] bool table_exists(std::string_view table_name);
    [[nodiscard]] std::vector<std::string> explain_query_plan(
        std::string_view sql,
        bind_value binder = nullptr
    );

    [[nodiscard]] transaction_guard transaction();
    void begin_transaction();
    void commit_transaction();
    void rollback_transaction() noexcept;

    [[nodiscard]] bool in_transaction() const noexcept { return in_transaction_; }
    [[nodiscard]] std::int64_t last_insert_rowid() const noexcept;
    [[nodiscard]] int changes() const noexcept;

    void close() noexcept;

private:
    sqlite3* handle_{nullptr};
    bool is_open_{false};
    bool in_transaction_{false};
};

} // namespace zol::sqlite

#endif // ZOL_SQLITE_DATABASE_HANDLER_H_
