cmake_minimum_required(VERSION 3.16)

project(voodoo_kmdf LANGUAGES C)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake)
find_package(WDK REQUIRED)
include(VoodooDriverVersion)

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/voodoo_kmdf.inf.in
    ${CMAKE_CURRENT_BINARY_DIR}/voodoo_kmdf.inf
    @ONLY
)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/driver_version.txt" "${VOODOO_DRIVER_VERSION}")

wdk_add_driver(voodoo_kmdf
    KMDF 1.15
    src/voodoo_kmdf.c
    src/voodoo_rom.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/hwinit/hwcbios.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/hwinit/hwcboot.c
)

target_include_directories(voodoo_kmdf PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/hwinit
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/fxmisc
    ${CMAKE_CURRENT_SOURCE_DIR}/../../glide3x/h5/incsrc
)
