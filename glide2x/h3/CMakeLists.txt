# Glide2x for the Voodoo Banshee/Voodoo3 (glide2x_voodoo3) and the Voodoo4/5
# (glide2x_voodoo45), from one source tree.
#
# The Glide2x sources (glide/src) are the ones of the former glide2x/h3 with the
# Napalm (VSA-100) support that KoolSmoky ported from Glide3x, taken over from
# https://codeberg.org/gtxe/voodoo5_glide2x.ovl. The Napalm code is behind
# FX_GLIDE_NAPALM, like in glide3x/h5. The hardware layer (minihwc, cinit,
# incsrc, the BIOS-less boot) is the one of glide3x/h5, it is shared and is not
# copied.
#
# The root CMakeLists.txt adds this directory once per library and sets
# GLIDE2X_NAPALM first: ON for glide2x_voodoo45, OFF for glide2x_voodoo3.
# It cannot be built on its own, it needs the libraries of common/ and swlibs/.

if(NOT DEFINED GLIDE2X_NAPALM)
    message(FATAL_ERROR "glide2x/h3 is only built from the root CMakeLists.txt")
endif()
if(GLIDE2X_NAPALM)
    set(GLIDE2X_NAME glide2x_voodoo45)
    set(GLIDE2X_DESCRIPTION "Glide2x API for Voodoo Banshee/3/4/5")
else()
    set(GLIDE2X_NAME glide2x_voodoo3)
    set(GLIDE2X_DESCRIPTION "Glide2x API for Voodoo Banshee/Voodoo3")
endif()

project(${GLIDE2X_NAME} VERSION 1.0 DESCRIPTION "${GLIDE2X_DESCRIPTION}" LANGUAGES C)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)
include(GlideDll)
include(GlideFxGasm)
include(GlideWin9x)

if(WIN32 AND BUILD_32BIT)
    enable_language(ASM_NASM)
endif()

set(GLIDE2_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(GLIDE3_H5_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../glide3x/h5)
set(CINIT_DIR ${GLIDE3_H5_DIR}/cinit)
set(MINIHWC_DIR ${GLIDE3_H5_DIR}/minihwc)
set(GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)

# The variable of glide3x/h5 that hwinit uses.
set(GLIDE_H5_DIR ${GLIDE3_H5_DIR})
if((NOT WIN32 OR GLIDE_WIN_KMDF) AND NOT TARGET voodoo_hwinit)
    add_subdirectory(${GLIDE3_H5_DIR}/hwinit ${CMAKE_CURRENT_BINARY_DIR}/hwinit)
endif()

set(GLIDE_SOURCES
    ${GLIDE2_DIR}/glide/src/fifo.c
    ${GLIDE2_DIR}/glide/src/gsplash.c
    ${GLIDE2_DIR}/glide/src/g3df.c
    ${GLIDE2_DIR}/glide/src/gu.c
    ${GLIDE2_DIR}/glide/src/guclip.c
    ${GLIDE2_DIR}/glide/src/gpci.c
    ${GLIDE2_DIR}/glide/src/gump.c
    ${GLIDE2_DIR}/glide/src/diglide.c
    ${GLIDE2_DIR}/glide/src/disst.c
    ${GLIDE2_DIR}/glide/src/ditex.c
    ${GLIDE2_DIR}/glide/src/gbanner.c
    ${GLIDE2_DIR}/glide/src/gerror.c
    ${GLIDE2_DIR}/glide/src/gmovie.c
    ${GLIDE2_DIR}/glide/src/digutex.c
    ${GLIDE2_DIR}/glide/src/ddgump.c
    ${GLIDE2_DIR}/glide/src/gaa.c
    ${GLIDE2_DIR}/glide/src/gdraw.c
    ${GLIDE2_DIR}/glide/src/gglide.c
    ${GLIDE2_DIR}/glide/src/glfb.c
    ${GLIDE2_DIR}/glide/src/gsst.c
    ${GLIDE2_DIR}/glide/src/gtex.c
    ${GLIDE2_DIR}/glide/src/gtexdl.c
    ${GLIDE2_DIR}/glide/src/gutex.c
    ${GLIDE2_DIR}/glide/src/xtexdl_def.c
    ${GLIDE2_DIR}/glide/src/cpudtect_stubs.c
    # The C routines draw the triangles, never the assembler ones.
    ${GLIDE2_DIR}/glide/src/gxdraw.c
)

if(WIN32)
    set(GLIDE_OUTSIDE_SOURCES
        ${MINIHWC_DIR}/hwcio.c
        ${MINIHWC_DIR}/gdebug.c
        ${MINIHWC_DIR}/minihwc.c
    )
    if(GLIDE_WIN_KMDF)
        # Windows 10 and newer are using the KMDF driver.
        # They share the HWC library with the Linux build.
        list(APPEND GLIDE_OUTSIDE_SOURCES
            ${MINIHWC_DIR}/lin_mode.c
            ${MINIHWC_DIR}/gpio.c
            ${MINIHWC_DIR}/win_boot.c
            ${CINIT_DIR}/h3cinit.c
        )

        # Windows 10/11 most likely use UEFI, so we should initialize the card manually.
        if(NOT BUILD_HAL_CSIM)
            set(GLIDE_BIOS_BOOT ON)
        endif()
    else()
        if(BUILD_32BIT)
            # Only relevant for Win9x.
            set(GLIDE_ASM_SOURCES ${MINIHWC_DIR}/win9x.asm)
        endif()
    endif()
else()
    set(GLIDE_OUTSIDE_SOURCES
        ${MINIHWC_DIR}/hwcio.c
        ${MINIHWC_DIR}/gdebug.c
        ${MINIHWC_DIR}/minihwc.c
        ${MINIHWC_DIR}/lin_mode.c
        ${MINIHWC_DIR}/gpio.c
        ${CINIT_DIR}/h3cinit.c
        ${FXMISC_DIR}/fxos.c
        ${FXMISC_DIR}/fximg.c
    )
    # Boots cards whose video BIOS did not run, see glide3x/h5.
    list(APPEND GLIDE_OUTSIDE_SOURCES ${MINIHWC_DIR}/lin_boot.c)
    set(GLIDE_BIOS_BOOT ON)
endif()

# Compile configuration shared by the DLL and the fxgasm header generator,
# both have to see the same structure layouts.
add_library(${PROJECT_NAME}_config INTERFACE)

target_include_directories(${PROJECT_NAME}_config INTERFACE
    ${GLIDE2_DIR}/glide/src
    ${GLIDE3_H5_DIR}/incsrc
    ${GLIDE3_H5_DIR}/minihwc
    ${CINIT_DIR}
    ${CMAKE_SOURCE_DIR}/swlibs/newpci/pcilib
    ${GENERATED_DIR}
)

target_link_libraries(${PROJECT_NAME}_config INTERFACE
    glide_common
    fxmisc
    fxmemmap
)

target_compile_definitions(${PROJECT_NAME}_config INTERFACE
    # general
    -D__3Dfx_PCI_CFG__
    -DGLIDE_HW_TRI_SETUP=1
    -DGLIDE_INIT_HWC
    -DGLIDE_PACKED_RGB=0
    -DGLIDE_TRI_CULLING=1
    -DGLIDE_DEFAULT_GAMMA=1.3f
    -DGLIDE_LIB=1
    -DHAL_HW=1
    -DUSE_PACKET_FIFO=1
    -DGLIDE_PACKET3_TRI_SETUP=1

    # subsystem, the chips of glide3x/h5: Banshee/Voodoo3 (H3, H4)
    -DH3
    -DH4

    # other
    -DGLIDE_PLUG
    -DGLIDE_SPLASH
    -DGLIDE_DISPATCH_DOWNLOAD=1
    -DGLIDE_CHIP_BROADCAST=1
    -DGLIDE_BLIT_CLEAR=1
    -DGL_X86

    # Do not use the ASM routines, but the C triangle setup routines instead
    -DGLIDE_USE_C_TRISETUP=1
)

# Without it this is the Glide2x of the Voodoo Banshee and Voodoo3, which has
# none of the Napalm registers, state and packets.
if(GLIDE2X_NAPALM)
    target_compile_definitions(${PROJECT_NAME}_config INTERFACE
        -DFX_GLIDE_NAPALM=1
        -DGLIDE_CHECK_TRILINEAR=1
    )
endif()

if(NOT BUILD_32BIT)
    target_compile_definitions(${PROJECT_NAME}_config INTERFACE -DGLIDE_BUILD_64BIT)
endif()

if(GLIDE_BIOS_BOOT)
    target_compile_definitions(${PROJECT_NAME}_config INTERFACE
        -DHWC_BIOS_BOOT=1
    )
endif()

if(WIN32)
    if(GLIDE_WIN_KMDF)
        # Windows 10 and newer are using the KMDF driver.
        target_compile_definitions(${PROJECT_NAME}_config INTERFACE
            -DGLIDE_WIN_KMDF=1
            -D__WIN32__
        )
    else()
        # Windows 9x - XP Driver. WINNT must not be defined, it selects the
        # Windows NT kernel mode driver interface instead of the Win9x one.
        target_compile_definitions(${PROJECT_NAME}_config INTERFACE
            -DHWC_EXT_INIT=1
            -DHWC_ACCESS_DDRAW=1
        )
    endif()
    target_compile_definitions(${PROJECT_NAME}_config INTERFACE
        -DFX_DLL_ENABLE
        -DNEED_MSGFILE_ASSIGN
        _NASM_BUILD_FOR_WIN32
    )
    if(NOT MSVC)
        target_compile_options(${PROJECT_NAME}_config INTERFACE $<$<COMPILE_LANGUAGE:C>:-UWINNT>)
    endif()
else()
    target_compile_definitions(${PROJECT_NAME}_config INTERFACE
        -D__linux__
        -DGLIDE_CHECK_CONTEXT
        _NASM_BUILD_FOR_LINUX
    )
endif()

if(MSVC)
    target_compile_definitions(${PROJECT_NAME}_config INTERFACE -D__MSC__=1)
endif()

target_compile_definitions(${PROJECT_NAME}_config INTERFACE
    $<$<CONFIG:Debug>:GDBG_INFO_ON>
    $<$<CONFIG:Debug>:GLIDE_DEBUG>
    $<$<CONFIG:Debug>:GLIDE_SANITY_ASSERT>
    $<$<CONFIG:Debug>:GLIDE_SANITY_SIZE>
)

glide_add_fxgasm_headers(${PROJECT_NAME}_fxgasm
    SOURCE ${GLIDE2_DIR}/glide/src/fxgasm_tool/src/fxgasm.c
    CONFIG ${PROJECT_NAME}_config
    OUTPUT_DIR ${GENERATED_DIR}
    GLIDE_SOURCE_DIR ${GLIDE2_DIR}/glide/src
)

add_library(${PROJECT_NAME}_objects OBJECT
    ${GLIDE_SOURCES}
    ${GLIDE_OUTSIDE_SOURCES}
    ${GLIDE_ASM_SOURCES})
target_link_libraries(${PROJECT_NAME}_objects PRIVATE ${PROJECT_NAME}_config pcilib)
add_dependencies(${PROJECT_NAME}_objects ${PROJECT_NAME}_fxgasm)
if(GLIDE_BIOS_BOOT)
    target_link_libraries(${PROJECT_NAME}_objects PRIVATE voodoo_hwinit)
endif()

glide_add_dll(${PROJECT_NAME} OBJECTS ${PROJECT_NAME}_objects OUTPUT_NAME glide2x)
target_link_libraries(${PROJECT_NAME} PUBLIC ${PROJECT_NAME}_config pcilib)
if(GLIDE_BIOS_BOOT)
    target_link_libraries(${PROJECT_NAME} PRIVATE voodoo_hwinit)
endif()
if(UNIX)
    target_link_libraries(${PROJECT_NAME} PRIVATE m)
endif()
glide_check_win9x_compatibility(${PROJECT_NAME})

if(WIN32 AND NOT GLIDE_WIN_KMDF)
    target_link_libraries(${PROJECT_NAME} PUBLIC dxguid.lib ddraw.lib)
endif()
