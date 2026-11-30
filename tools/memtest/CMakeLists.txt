# Memory test of the frame buffer of a Voodoo3/4/5.
#
#   memtest         The test patterns, on any memory (memtest.c). Also used
#                   by the unit tests.
#   voodoo_memtest  The test program for a card on Linux, through sysfs. Not
#                   built for the simulated board (BUILD_HAL_CSIM).

add_library(memtest STATIC memtest.c)
target_include_directories(memtest PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${FXMISC_DIR}
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT BUILD_HAL_CSIM)
    add_executable(voodoo_memtest
        voodoo_memtest.c
        ${CMAKE_SOURCE_DIR}/glide3x/h5/minihwc/hwcbios.c
    )
    target_include_directories(voodoo_memtest PRIVATE
        ${CMAKE_SOURCE_DIR}/glide3x/h5/incsrc
        ${CMAKE_SOURCE_DIR}/glide3x/h5/minihwc
    )
    target_link_libraries(voodoo_memtest PRIVATE memtest)
endif()
