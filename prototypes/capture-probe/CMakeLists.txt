cmake_minimum_required(VERSION 3.22)
project(capture_probe LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(capture-probe main.cpp)
target_compile_definitions(capture-probe PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(capture-probe PRIVATE /W4 /permissive-)
target_link_libraries(capture-probe PRIVATE mmdevapi ole32)
