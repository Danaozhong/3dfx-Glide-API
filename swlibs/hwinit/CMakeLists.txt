# voodoo_hwinit: boots a Voodoo3/4/5 whose video BIOS did not run, with the
# configuration table of its BIOS. Used by Glide (minihwc/lin_boot.c) and by
# tools/memtest, and independent of minihwc.
#
#   hwcbios.c   reads the configuration table from a ROM image
#   hwcboot.c   programs the registers of the card with it
#   hwcsysfs.c  finds the card and reads its ROM through sysfs (Linux only)

set(HWINIT_SOURCES
    hwcbios.c
    hwcboot.c
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND HWINIT_SOURCES hwcsysfs.c)
endif()

add_library(voodoo_hwinit STATIC ${HWINIT_SOURCES})
target_include_directories(voodoo_hwinit 
PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${FXMISC_DIR}
PRIVATE
    ${CMAKE_SOURCE_DIR}/glide3x/h5/incsrc
)
# Linked into the shared Glide library.
set_target_properties(voodoo_hwinit PROPERTIES POSITION_INDEPENDENT_CODE ON)
