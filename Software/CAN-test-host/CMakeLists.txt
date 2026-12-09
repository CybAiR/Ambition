cmake_minimum_required(VERSION 3.16)

project(CAN-test-host LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(CAN-test-host
    src/main.cpp
    src/SocketCAN.cpp
)

target_include_directories(CAN-test-host PRIVATE
    include
)

target_compile_options(CAN-test-host PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)