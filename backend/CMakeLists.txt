cmake_minimum_required(VERSION 3.16)
project(indbank_api CXX)

# ---------------------------------------------------------------
# C++ 标准：定为 20。
# Drogon 的协程 API（execSqlCoro / newTransactionCoro）需要 C++20 + GCC>=11。
# B6 资金引擎的转账事务在一个事务内要跑 6 条 SQL，
# 用 C++17 回调式会写成 6 层嵌套 lambda，无法维护。
#
# ⚠️ 这与总体规划里写的 "C++17" 有出入，需同步更新到设计报告技术栈表。
# ---------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# GCC 10 需要显式开启协程；GCC 11+ 在 C++20 下默认开启
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 11.0)
  add_compile_options(-fcoroutines)
endif()

find_package(Drogon CONFIG REQUIRED)
find_package(Threads REQUIRED)

file(GLOB_RECURSE INDBANK_SOURCES CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/main.cc
     ${CMAKE_CURRENT_SOURCE_DIR}/controllers/*.cc
     ${CMAKE_CURRENT_SOURCE_DIR}/services/*.cc
     ${CMAKE_CURRENT_SOURCE_DIR}/db/*.cc
     ${CMAKE_CURRENT_SOURCE_DIR}/filters/*.cc)

add_executable(${PROJECT_NAME} ${INDBANK_SOURCES})

target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(${PROJECT_NAME} PRIVATE Drogon::Drogon Threads::Threads)

target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra)

# ------------------------------------------------------------
# 注意：本项目的编译产物目录在 WSL ext4（~/build/indbank-backend），
# 不在源码目录。原因：源码位于 /mnt/e（DrvFs），
# 在 DrvFs 上写几千个 .o 文件比 ext4 慢一个数量级。
# 构建命令见 scripts/wsl/dev-backend.sh
# ------------------------------------------------------------
