cmake_minimum_required(VERSION 3.16)
project(mydb LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})

# 从下往上：页文件 -> 记录 / 索引 -> 系统管理 -> 解析 -> 查询 -> main
add_executable(mydb
    src/common/value.cpp
    src/fs/page_file.cpp
    src/record/record_file.cpp
    src/index/bplus_tree.cpp
    src/system/meta.cpp
    src/system/table.cpp
    src/system/catalog.cpp
    src/parser/parser.cpp
    src/query/executor.cpp
    src/query/select.cpp
    src/query/semantic.cpp
    src/main.cpp
)
target_include_directories(mydb PRIVATE src)
target_compile_options(mydb PRIVATE -O2)
