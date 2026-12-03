cmake_minimum_required(VERSION 3.22)
project(thor_shared CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(xlate)
add_subdirectory(xrt)
