# Windows 64-bit programs from Linux: cmake -B build/windows -DCMAKE_TOOLCHAIN_FILE=cmake/mingw.cmake -DSDL2_DIR=...
set(CMAKE_SYSTEM_NAME Windows)
find_program(MINGW_POSIX x86_64-w64-mingw32-g++-posix)     # Debian and Ubuntu have two of them, and only this one has std::thread
if(MINGW_POSIX)
    set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
else()
    set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
endif()
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
