cmake_minimum_required(VERSION 3.16)

project(voodoo_kmdf LANGUAGES C)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake)
find_package(WDK REQUIRED)

wdk_add_driver(voodoo_kmdf
    KMDF 1.15
    src/voodoo_kmdf.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/hwinit/hwcbios.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/hwinit/hwcboot.c
)

target_include_directories(voodoo_kmdf PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/hwinit
    ${CMAKE_CURRENT_SOURCE_DIR}/../../swlibs/fxmisc
    ${CMAKE_CURRENT_SOURCE_DIR}/../../glide3x/h5/incsrc
)
