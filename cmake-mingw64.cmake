# Cross-build for 64-bit Windows: cmake -DCMAKE_TOOLCHAIN_FILE=cmake-mingw64.cmake -DSDL3_DIR=<SDL3 mingw>/lib/cmake/SDL3
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
