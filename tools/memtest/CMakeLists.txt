# Memory test of the frame buffer of a Voodoo3/4/5.
#
#   memtest         The test patterns, on any memory (memtest.cpp). Also used
#                   by the unit tests.
#   voodoo_memtest  The test program for a card on Linux (sysfs) or DOS (DJGPP).
#                   It boots the card with voodoo_hwinit if needed, and does not
#                   need Glide. Not built for the simulated board
#                   (BUILD_HAL_CSIM).

add_library(memtest STATIC memtest.cpp)
target_include_directories(memtest PUBLIC 
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/glide3x/h5/incsrc
)
target_compile_features(memtest PUBLIC cxx_std_17)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT BUILD_HAL_CSIM)
    add_executable(voodoo_memtest voodoo_memtest.cpp card_linux.cpp)
    target_link_libraries(voodoo_memtest PRIVATE memtest voodoo_hwinit)
endif()

if(GLIDE_TARGET_DOS)
    add_executable(voodoo_memtest voodoo_memtest.cpp card_dos.cpp)
    target_link_libraries(voodoo_memtest PRIVATE memtest voodoo_hwinit pcilib)
endif()
