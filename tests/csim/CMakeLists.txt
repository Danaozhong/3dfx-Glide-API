# Integration tests of the Glide3x library against the chip simulator
# (swlibs/csim). They use the public Glide API of the built library, and read
# the statistics and the swapped images of the simulated board.
#
# The timeout of the tests matters here: a register missing in the simulated board
# typically shows up as Glide waiting forever.

set(CSIM_SMOKE_TEST_ARGS "")
if(NOT GLIDE_NAPALM)
    set(CSIM_SMOKE_TEST_ARGS NO_DISCOVERY)
endif()
glide_add_gtest(csim_smoke_test
    SOURCES csim_smoke_test.cpp
    LIBRARIES glide3x_voodoo345 teapot_scene quake_scene
    ${CSIM_SMOKE_TEST_ARGS}
)
# The images that the tests expect, and their input data: the thumbnails of
# the Quake map (expectLikeGolden) and the compressed sample textures
# (CompressesSampleTexturesLikeTheGoldenImage).
target_compile_definitions(csim_smoke_test PRIVATE
    QUAKE_DATA_DIR="${QUAKE_DATA_DIR}"
    CSIM_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
    CSIM_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
)

# With GLIDE_NAPALM=OFF Glide is the one of the Voodoo Banshee/3, and the
# simulated board is a Voodoo Banshee: one TMU, no pixel extensions. Only the
# tests that work on it run.
if(GLIDE_NAPALM)
    target_compile_definitions(csim_smoke_test PRIVATE FX_GLIDE_NAPALM=1)
else()
    add_test(NAME csim_banshee_board
             COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:csim_smoke_test>
                     --gtest_filter=GlideCsim.ReportsTheBoard:GlideCsim.DrawsGouraudShadedTriangles:GlideCsim.BlendsWithTheColorBuffer:GlideCsim.FogsWithTheFogTable)
    set_tests_properties(csim_banshee_board PROPERTIES TIMEOUT 60
                         ENVIRONMENT "CSIM_WINDOW=0")
endif()

# Unit tests of the texture decoders, built from their source file alone.
glide_add_gtest(csim_texture_compression_test
    SOURCES texture_compression_test.cpp ${CMAKE_SOURCE_DIR}/swlibs/csim/src/texture_compression.cpp
)
target_include_directories(csim_texture_compression_test PRIVATE ${CMAKE_SOURCE_DIR}/swlibs/csim/src)
target_compile_features(csim_texture_compression_test PRIVATE cxx_std_17)
