cmake_minimum_required(VERSION 3.16)

project(sqlite3 LANGUAGES CXX C)

add_library(sqlite3 STATIC
    sqlite-amalgamation-3540100/sqlite3.c
)

target_include_directories(sqlite3 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/sqlite-amalgamation-3540100
)

# SQLite3 推荐编译选项
target_compile_definitions(sqlite3 PRIVATE
    SQLITE_ENABLE_COLUMN_METADATA=1
    SQLITE_ENABLE_SESSION=1
    SQLITE_ENABLE_PREUPDATE_HOOK=1
    SQLITE_THREADSAFE=1
    SQLITE_OMIT_LOAD_EXTENSION=1
)

# MSVC 特定选项
if(MSVC)
    target_compile_options(sqlite3 PRIVATE /utf-8)
endif()
