# Integration tests of the Glide3x library against the chip simulator
# (swlibs/csim). They use the public Glide API of the built library, and read
# the statistics and the swapped images of the simulated board.
#
# The timeout of the tests matters here: a register missing in the simulated board
# typically shows up as Glide waiting forever.

glide_add_gtest(csim_smoke_test
    SOURCES csim_smoke_test.cpp
    LIBRARIES ${CMAKE_PROJECT_NAME} teapot_scene
)

# Unit tests of the texture decoders, which do not depend on the rest of the
# simulator.
glide_add_gtest(csim_texture_compression_test
    SOURCES texture_compression_test.cpp ${CMAKE_SOURCE_DIR}/swlibs/csim/src/texture_compression.cpp
)
target_include_directories(csim_texture_compression_test PRIVATE ${CMAKE_SOURCE_DIR}/swlibs/csim/src)
target_compile_features(csim_texture_compression_test PRIVATE cxx_std_17)
