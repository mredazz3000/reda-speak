cmake_minimum_required(VERSION 3.15)
project(reda_speak LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# OFF: the small 32-bit exe that uses the voices installed in Windows (SAPI).
# ON:  the x64 build that carries Piper and its voices inside the folder.
option(REDA_BUNDLED "Build with the bundled Piper voices" OFF)

# WIN32 -> /SUBSYSTEM:WINDOWS, so double-clicking opens the window and no console.
add_executable(reda-speak WIN32 src/main.cpp)

# /utf-8 so the Arabic string literals in the source compile to the right UTF-16.
# _WIN32_WINNT=0x0601: target Windows 7. MSVC's STL picks CreateFile2 and friends
# when the target is Windows 8 or later, and those do not exist on Windows 7.
target_compile_options(reda-speak PRIVATE /utf-8 /W3)
target_compile_definitions(reda-speak PRIVATE _WIN32_WINNT=0x0601 WIN32_LEAN_AND_MEAN)
target_link_libraries(reda-speak PRIVATE ole32 oleaut32 user32 gdi32 advapi32 winmm)

if(REDA_BUNDLED)
    # libpiper is a DLL built with the dynamic CRT, so this side must match it.
    set_property(TARGET reda-speak PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
    target_sources(reda-speak PRIVATE src/piper_engine.cpp)
    target_compile_definitions(reda-speak PRIVATE PIPER_ENABLED)
    target_include_directories(reda-speak PRIVATE "${PIPER_INCLUDE_DIR}")
    # libpiper installs piper.lib/piper.dll (project name "piper") next to
    # onnxruntime.lib; glob them so a rename upstream cannot break the link.
    file(GLOB PIPER_LIBS "${PIPER_LIB_DIR}/*.lib")
    target_link_libraries(reda-speak PRIVATE ${PIPER_LIBS})
else()
    # Static CRT (/MT): no VCRUNTIME140.dll to copy next to it on Windows 7.
    set_property(TARGET reda-speak PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()
