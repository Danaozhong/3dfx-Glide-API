# Tests of Glide, written with GoogleTest. Enabled with GLIDE_BUILD_TESTS, run
# them with ctest.
#
#   csim/  Integration tests of the Glide3x library against the chip simulator
#          simulator, only built with BUILD_HAL_CSIM.
#   win32/ Unit tests of the Windows specific code of the Glide3x library.
#   hwinit/  Unit tests of the boot code of glide3x/h5/hwinit, and of the
#            sizes of the mappings of the card (minihwc/hwcmap.h).
#   memtest/ Unit tests of the memory test patterns of tools/memtest.

include(GlideGoogleTest)

add_subdirectory(memtest)

if(BUILD_HAL_CSIM)
    add_subdirectory(csim)
endif()

if(NOT WIN32)
    add_subdirectory(hwinit)
endif()

if(WIN32)
    add_subdirectory(win32)
endif()
