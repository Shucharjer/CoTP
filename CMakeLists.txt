cmake_minimum_required(VERSION 3.19)

project(CoTP)

set(CMAKE_CXX_STANDARD 20 CACHE STRING "The C++ standard to use")

list(INSERT CMAKE_MODULE_PATH 0 ${CMAKE_CURRENT_SOURCE_DIR}/cmake/modules)

add_library(CoTP INTERFACE)
target_include_directories(CoTP INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

include(exec)


set(test_dir ${CMAKE_CURRENT_SOURCE_DIR}/test)
exec_dir(${test_dir} "" ${CMAKE_CURRENT_BINARY_DIR} true CoTP)
