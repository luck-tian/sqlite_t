# `sqlite_t` — Modern C++20 RAII SQLite3 Engine Wrapper

[![CI](https://github.com/htianlabs/sqlite_t/actions/workflows/ci.yml/badge.svg)](https://github.com/htianlabs/sqlite_t/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/htianlabs/sqlite_t?color=brightgreen)](https://github.com/htianlabs/sqlite_t/releases)
[![C++20](https://img.shields.io/badge/Standard-C%2B%2B20-blue.svg)](./CMakeLists.txt)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](./LICENSE)

Lightweight, zero-overhead **Modern C++20** data-access layer (`zol::sqlite`) around embedded SQLite3—featuring **C++20 `concepts`-constrained variadic parameter binding**, **zero-copy `std::string_view` & `std::span<const uint8_t>` column readers**, **move-only RAII statement lifecycles**, and **exception-safe ACID `transaction_guard`**.

Originally created in 2022 for Linux node persistence and modernized to strict C++20 (`-Wall -Wextra -Wpedantic -Werror` / `/W4 /WX`) by **Hongliang Tian** ([H. Tian Labs](https://htianlabs.com)).

---

## Key C++20 Design Highlights

- **Compile-Time Checked Variadic Binding (`concepts` + Fold Expressions)**:
  `stmt.bind_all(args...)` dispatches integers, floating-point values, booleans, `std::string_view`, `std::span<const uint8_t>` / `std::span<const std::byte>`, and `std::optional<T>` (`std::nullopt` → SQL `NULL`) at compile time without heap-allocated `std::function` wrappers on the hot path.
- **Zero-Copy Column Views**:
  `cursor.text_view(col)` and `cursor.blob_span(col)` expose `std::string_view` and `std::span<const uint8_t>` directly over SQLite's row buffer without redundant `std::string` or `std::vector` allocations.
- **Move-Only Deterministic RAII**:
  `sqlite3_database` and `sqlite3_prepared_statement` forbid accidental shallow copying and release native handles deterministically via `sqlite3_finalize` and `sqlite3_close_v2`.
- **Exception-Safe ACID `transaction_guard`**:
  Starts a `BEGIN IMMEDIATE` transaction and automatically issues `ROLLBACK` on scope exit unless `.commit()` is explicitly reached.

---

## Quick Usage Example

```cpp
#include "database_handler.h"
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

using namespace std::string_view_literals;
using zol::sqlite::sqlite3_database;

int main() {
    sqlite3_database db("data/node_state.db");
    db.enable_wal_mode();

    db.execute(R"(
        CREATE TABLE IF NOT EXISTS tx_records (
            id      INTEGER PRIMARY KEY AUTOINCREMENT,
            acct    TEXT NOT NULL,
            amount  INTEGER NOT NULL,
            memo    TEXT NULL,
            payload BLOB NOT NULL
        );
    )");

    const std::vector<std::uint8_t> blob{0x01, 0x02, 0x03, 0x04};

    {
        auto tx = db.transaction(); // Auto-rollbacks on exception or early return
        db.execute_params(
            "INSERT INTO tx_records (acct, amount, memo, payload) VALUES (?, ?, ?, ?);",
            "acct:1001"sv,
            std::int64_t{50000},
            std::optional<std::string>{std::nullopt},
            std::span<const std::uint8_t>{blob}
        );
        tx.commit();
    }

    auto cur = db.query("SELECT acct, amount, memo, payload FROM tx_records WHERE acct = ?;", "acct:1001"sv);
    while (cur.next()) {
        std::string_view acct = cur.text_view(0);              // Zero-copy UTF-8 view
        std::int64_t amount = cur.int64_value(1);
        std::optional<std::string> memo = cur.optional_string(2);
        std::span<const std::uint8_t> raw = cur.blob_span(3);  // Zero-copy BLOB span
    }
}
```

---

## Build & Run Tests (CMake + CTest)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DSQLITE_T_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```
