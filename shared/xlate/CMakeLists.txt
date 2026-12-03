cmake_minimum_required(VERSION 3.22)
project(xlate CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zydis
    GIT_REPOSITORY https://github.com/zyantific/zydis.git
    GIT_TAG v4.1.1
    GIT_SHALLOW TRUE
    GIT_SUBMODULES_RECURSE TRUE)
FetchContent_MakeAvailable(zydis)

find_package(LLVM REQUIRED CONFIG)
message(STATUS "LLVM ${LLVM_PACKAGE_VERSION} from ${LLVM_DIR}")

add_library(xlate STATIC
    src/pe.cpp
    src/image.cpp
    src/discover.cpp
    src/lift.cpp
    src/lift_sse.cpp
    src/compile.cpp)
target_include_directories(xlate PUBLIC include)
target_include_directories(xlate SYSTEM PUBLIC ${LLVM_INCLUDE_DIRS})
target_compile_definitions(xlate PUBLIC ${LLVM_DEFINITIONS})
if(LLVM_LINK_LLVM_DYLIB)
    target_link_libraries(xlate PUBLIC Zydis LLVM)
else()
    llvm_map_components_to_libnames(XLATE_LLVM_LIBS core support passes target analysis
        aarch64codegen aarch64asmparser aarch64desc aarch64info orcjit jitlink executionengine)
    target_link_libraries(xlate PUBLIC Zydis ${XLATE_LLVM_LIBS})
endif()

if(NOT ANDROID)
    add_executable(xlate-report tools/xlate_report.cpp)
    target_link_libraries(xlate-report PRIVATE xlate)
    add_executable(xlate-lift tools/xlate_lift.cpp)
    target_link_libraries(xlate-lift PRIVATE xlate)
endif()

if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    add_executable(xlate-difftest tools/difftest/difftest.cpp)
    target_link_libraries(xlate-difftest PRIVATE xlate)
    set(XLATE_DIFFREF ${CMAKE_CURRENT_BINARY_DIR}/xlate-diffref)
    add_custom_command(
        OUTPUT ${XLATE_DIFFREF}
        COMMAND ${CMAKE_CXX_COMPILER} -arch x86_64 -std=c++20 -O1
                -I${CMAKE_CURRENT_SOURCE_DIR}/include
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/difftest/ref.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/difftest/ref_x64.S
                -o ${XLATE_DIFFREF}
        DEPENDS tools/difftest/ref.cpp tools/difftest/ref_x64.S tools/difftest/common.h include/xlate/cpu.h
        VERBATIM)
    add_custom_target(diffref-x64 ALL DEPENDS ${XLATE_DIFFREF})
endif()
