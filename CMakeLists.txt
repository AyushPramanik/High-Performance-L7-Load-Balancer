cmake_minimum_required(VERSION 3.24)

project(loadbalancer VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(LB_ASAN "Enable address and undefined behavior sanitizers" OFF)
option(LB_TSAN "Enable thread sanitizer" OFF)

if(LB_ASAN AND LB_TSAN)
    message(FATAL_ERROR "Select only one sanitizer mode")
endif()

if(LB_ASAN)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
elseif(LB_TSAN)
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
endif()

find_package(Threads REQUIRED)
find_package(Boost 1.83 CONFIG REQUIRED)
find_package(yaml-cpp CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)

add_library(
    lb_core
    src/config/config.cpp
    src/balancer/balancer.cpp
    src/server/http_server.cpp
)
target_include_directories(lb_core PUBLIC include)
target_link_libraries(
    lb_core
    PUBLIC Boost::headers yaml-cpp::yaml-cpp spdlog::spdlog Threads::Threads
)
target_compile_options(
    lb_core
    PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow
)

include(CTest)
if(BUILD_TESTING)
    find_package(GTest CONFIG REQUIRED)
    add_executable(unit_tests tests/unit/core_test.cpp)
    target_link_libraries(unit_tests PRIVATE lb_core GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(unit_tests)
endif()

add_executable(loadbalancer src/main.cpp)
target_link_libraries(loadbalancer PRIVATE lb_core)

add_executable(example_backend examples/backend_server.cpp)
target_link_libraries(example_backend PRIVATE Boost::headers Threads::Threads)

if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(
        NAME proxy_integration
        COMMAND
            ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/integration/proxy_test.py
            $<TARGET_FILE:loadbalancer>
    )
    set_tests_properties(proxy_integration PROPERTIES TIMEOUT 30)
endif()
