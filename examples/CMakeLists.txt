# Example programs of Glide3x for Voodoo3/4/5.
#
#   teapot/  The Utah teapot, Gouraud shaded and depth buffered.
#   quake/   A map of LibreQuake, textured and lit with lightmaps on two TMUs
#            like GLQuake.
#   common/  What they share: windows, keys, saving frames as images.
#   3dfx/    The test programs of the 3dfx Glide3 SDK, built with
#            GLIDE_BUILD_3DFX_EXAMPLES.
#
# The teapot and Quake run on a Voodoo3/4/5 or on the simulated board
# (BUILD_HAL_CSIM), and can save the frames as images. They are not built for
# DRI, where Glide is the backend of Mesa.

if(NOT USE_DRI)
    add_subdirectory(common)
    add_subdirectory(teapot)
    add_subdirectory(quake)
endif()

if(GLIDE_BUILD_3DFX_EXAMPLES)
    add_subdirectory(3dfx)
endif()
