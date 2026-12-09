cmake_minimum_required (VERSION 3.22)

project(dickbot
    LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_executable(dickbot
    main.c
    sqlite3.c)

target_include_directories(dickbot
    PRIVATE
    ./)

target_link_libraries(dickbot
    PRIVATE
    cjson
    curl)