# Toolchain file for building 32-bit protected mode DOS programs and libraries
# with the DJGPP cross compiler (https://github.com/andrewwutw/build-djgpp).
#
# Typical usage:
#    *) put the DJGPP bin directory in PATH, e.g. export PATH=/opt/djgpp/bin:$PATH
#    *) cmake -DCMAKE_TOOLCHAIN_FILE=cmake/djgpp-i586.cmake -S glide2x/cvg -B build_dos
#
# The CI Docker image has DJGPP in /opt/djgpp and in the PATH.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR i586)
set(GLIDE_TARGET_DOS ON)

set(TOOLCHAIN_PREFIX i586-pc-msdosdjgpp)
set(CMAKE_C_COMPILER ${TOOLCHAIN_PREFIX}-gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_PREFIX}-g++)

# DJGPP programs get the suffix .exe, there are no shared libraries (the
# DXE modules are made by dxe3gen).
set(CMAKE_EXECUTABLE_SUFFIX ".exe")
set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS FALSE)

# The compiler check only builds a static library, it does not need to link
# a DOS program.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# Code is generated for GLIDE_TARGET_CPU. The default (Pentium) uses no CMOV,
# MMX or SSE, so the binaries also run on Pentium and K6 systems.
set(GLIDE_TARGET_CPU "pentium" CACHE STRING "CPU to generate code for (-march)")
set(CMAKE_C_FLAGS_INIT "-march=${GLIDE_TARGET_CPU}")

# modify default behavior of FIND_XXX() commands
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
