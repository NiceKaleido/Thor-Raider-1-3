include(FetchContent)
FetchContent_Declare(bcdec
    GIT_REPOSITORY https://github.com/iOrange/bcdec.git
    GIT_TAG 80859ed3b7afb1c527a2a99d70c61457bea72d0c
    SOURCE_SUBDIR no-cmake)
FetchContent_MakeAvailable(bcdec)

set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glslang
    GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
    GIT_TAG 16.5.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(glslang)

set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_MSL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(spirv_cross
    GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
    GIT_TAG vulkan-sdk-1.4.357.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(spirv_cross)

add_library(xrt STATIC
    src/runtime.cpp
    src/loader.cpp
    src/kernel32.cpp
    src/stubs.cpp
    src/steam.cpp
    src/user32.cpp
    src/opengl.cpp
    src/winmm.cpp
    src/clock.cpp
    src/glsl_es.cpp)
target_include_directories(xrt PUBLIC include PRIVATE ${bcdec_SOURCE_DIR} ${glslang_SOURCE_DIR})
target_link_libraries(xrt PUBLIC xlate PRIVATE glslang SPIRV glslang-default-resource-limits spirv-cross-glsl)

if(NOT ANDROID)
    find_package(SDL3 REQUIRED CONFIG)
    add_executable(thor-host tools/thor_host.cpp tools/platform_sdl.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp/game_state.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp/classic_model.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp/trm_model.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp/game_font.cpp)
    target_include_directories(thor-host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp ${bcdec_SOURCE_DIR})
    target_link_libraries(thor-host PRIVATE xrt SDL3::SDL3)
    add_executable(xrt-shadertest tools/shader_test.cpp)
    target_link_libraries(xrt-shadertest PRIVATE xrt)
endif()
