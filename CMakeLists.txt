cmake_minimum_required(VERSION 3.15)
project(WpvGifSupport LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Fetch MinHook
include(FetchContent)
FetchContent_Declare(
    minhook
    URL https://github.com/TsudaKageyu/minhook/archive/refs/tags/v1.3.3.zip
)
FetchContent_MakeAvailable(minhook)

file(GLOB MINHOOK_SOURCES
    "${minhook_SOURCE_DIR}/src/*.c"
    "${minhook_SOURCE_DIR}/src/hde/*.c"
)

add_executable(WpvGif WIN32 main.cpp resource.rc ${MINHOOK_SOURCES})

target_include_directories(WpvGif PRIVATE ${minhook_SOURCE_DIR}/include)
target_link_libraries(WpvGif PRIVATE gdiplus comctl32 shlwapi)

if(MSVC)
    set_property(TARGET WpvGif PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()