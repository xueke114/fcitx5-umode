# fcitx5-umode 构建脚本
#
# 目标：
#   umode_core      静态库：纯 C++ 数据加载与查询（lookup.h/.cpp），供插件与单测共用
#   umode           fcitx5 addon 动态库（libumode.so）
#   test_lookup     无显示依赖的单元测试（CTest）
#
# 构建依赖：libfcitx5core-dev（拉取 config/utils dev）、fcitx5-modules-dev（集成测试用）
# 配置示例：
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build -j
#   ctest --test-dir build --output-on-failure

cmake_minimum_required(VERSION 3.16)
project(fcitx5-umode VERSION 0.1.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Fcitx5Core REQUIRED)
# testfrontend_public.h 与 CMake 接口（fcitx5-modules-dev 提供），用于进程内集成测试。
find_package(Fcitx5Module REQUIRED COMPONENTS TestFrontend)

# 纯 C++ 查询核心：不链接 fcitx，便于独立单测。
add_library(umode_core STATIC
    src/lookup.cpp
)
target_include_directories(umode_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(umode_core PRIVATE -Wall -Wextra -Werror)
# 静态库会被链接进 libumode.so，必须生成位置无关代码。
set_target_properties(umode_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# fcitx5 addon 动态库：输出 libumode.so（addon 配置里 Library=libumode）。
add_library(umode MODULE
    src/umode.cpp
)
target_include_directories(umode PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(umode PRIVATE umode_core Fcitx5::Core)
target_compile_options(umode PRIVATE -Wall -Wextra -Werror)

# 单元测试（无需显示/无需 fcitx 实例）。
enable_testing()
add_executable(test_lookup tests/test_lookup.cpp)
target_link_libraries(test_lookup PRIVATE umode_core)
target_compile_options(test_lookup PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(test_lookup PRIVATE
    UMODE_COMPILE_TIME_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
)
add_test(NAME lookup COMMAND test_lookup)

# 集成测试：进程内启动隔离的 fcitx5 Instance + 系统拼音引擎 + testfrontend，不触碰桌面。
add_executable(test_integration tests/test_integration.cpp)
target_link_libraries(test_integration PRIVATE Fcitx5::Core Fcitx5::Module::TestFrontend)
target_compile_options(test_integration PRIVATE -Wall -Wextra -Werror)
target_compile_definitions(test_integration PRIVATE
    UMODE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    UMODE_BUILD_DIR="${CMAKE_CURRENT_BINARY_DIR}"
    UMODE_TEST_ENV_DIR="${CMAKE_CURRENT_BINARY_DIR}/testenv"
    UMODE_SOURCE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
)
add_test(NAME integration COMMAND test_integration)
# 集成测试需要先构建出 libumode.so 与测试数据。
add_dependencies(test_integration umode)
