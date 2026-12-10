cmake_minimum_required (VERSION 3.22)

project(dickbot
    LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_library(sqlite3
    STATIC
    sqlite3.c)

add_library(cJSON
    STATIC
    cJSON.c)

add_executable(dickbot
    main.c)

include_directories(./)

target_link_libraries(dickbot
    PRIVATE
    sqlite3
    cJSON
    curl)