cmake_minimum_required(VERSION 3.22)
project(thorraider CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../shared ${CMAKE_CURRENT_BINARY_DIR}/shared)

include(FetchContent)
FetchContent_GetProperties(bcdec)

add_library(thorraider SHARED
    jni_bridge.cpp
    platform_android.cpp
    game_font.cpp
    game_state.cpp
    trm_model.cpp
    classic_model.cpp)
target_include_directories(thorraider PRIVATE ${bcdec_SOURCE_DIR})
target_link_libraries(thorraider PRIVATE xrt android log EGL GLESv3 aaudio dl)
target_link_options(thorraider PRIVATE -Wl,--gc-sections -Wl,-z,max-page-size=16384)
