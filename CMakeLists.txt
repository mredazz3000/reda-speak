cmake_minimum_required(VERSION 3.15)
project(reda_speak LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# WIN32 -> /SUBSYSTEM:WINDOWS, so double-clicking opens the window and no console.
add_executable(reda-speak WIN32 src/main.cpp)

# Static CRT (/MT). This is what keeps the program a single file: no
# VCRUNTIME140.dll or MSVCP140.dll to copy next to it on Windows 7.
set_property(TARGET reda-speak PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")

# /utf-8 so the Arabic string literals in the source compile to the right UTF-16.
target_compile_options(reda-speak PRIVATE /utf-8 /W3)

target_link_libraries(reda-speak PRIVATE ole32 oleaut32 user32 gdi32 advapi32)
