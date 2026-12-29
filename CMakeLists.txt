cmake_minimum_required(VERSION 3.20)

project(sqlite_t VERSION 2.0.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(sqlite3_amalgamation STATIC sqlite3.c)
target_include_directories(sqlite3_amalgamation PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sqlite3_amalgamation PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_ENABLE_FTS5
    SQLITE_ENABLE_JSON1
    SQLITE_DEFAULT_FOREIGN_KEYS=1
)

add_library(sqlite_t STATIC
    sqlite_cursor.cpp
    sqlite_database.cpp
    sqlite_prepared_statement.cpp
)
target_include_directories(sqlite_t PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sqlite_t PUBLIC sqlite3_amalgamation)

if(MSVC)
    target_compile_options(sqlite_t PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(sqlite_t PRIVATE -Wall -Wextra -Wpedantic -Werror)
    find_package(Threads REQUIRED)
    target_link_libraries(sqlite3_amalgamation PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()

option(SQLITE_T_BUILD_TESTS "Build C++20 unit and transaction tests" ON)
if(SQLITE_T_BUILD_TESTS)
    enable_testing()
    add_executable(sqlite_cpp20_test tests/sqlite_cpp20_test.cpp)
    target_link_libraries(sqlite_cpp20_test PRIVATE sqlite_t)
    if(MSVC)
        target_compile_options(sqlite_cpp20_test PRIVATE /W4 /WX /permissive-)
    else()
        target_compile_options(sqlite_cpp20_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME sqlite_cpp20_test COMMAND sqlite_cpp20_test)
endif()
