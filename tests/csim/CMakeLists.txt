# Integration tests of the Glide3x library against the chip simulator
# (swlibs/csim). They use the public Glide API of the built library, and read
# the statistics and the swapped images of the simulated board.
#
# The timeout of the tests matters here: a register missing in the simulated board
# typically shows up as Glide waiting forever.

# The chips run in threads, which makes emulated builds (such as -m32 under
# qemu) a lot slower, hence the longer timeout.
set(CSIM_TEST_TIMEOUT 120)
glide_add_gtest(csim_smoke_test
    TIMEOUT ${CSIM_TEST_TIMEOUT}
    SOURCES csim_smoke_test.cpp
    LIBRARIES ${CMAKE_PROJECT_NAME} teapot_scene quake_scene
)
# The images that the tests expect, and their input data: the thumbnails of
# the Quake map (expectLikeGolden) and the compressed sample textures
# (CompressesSampleTexturesLikeTheGoldenImage).
target_compile_definitions(csim_smoke_test PRIVATE
    QUAKE_DATA_DIR="${QUAKE_DATA_DIR}"
    CSIM_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
    CSIM_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
)

# The same tests on SLI boards with 2 and 4 chips, which have to render the
# same images. SplitsTheScanlinesBetweenTheChips checks the share of each chip.
# The properties of gtest_discover_tests cannot hold lists, so the second
# variable needs ENVIRONMENT_MODIFICATION.
if(CMAKE_VERSION VERSION_LESS 3.22)
    message(STATUS "Chip simulator: the SLI tests need CMake 3.22")
else()
    foreach(chips 2 4)
        gtest_discover_tests(csim_smoke_test TEST_PREFIX "Sli${chips}." DISCOVERY_MODE PRE_TEST
                             DISCOVERY_TIMEOUT 120
                             PROPERTIES TIMEOUT ${CSIM_TEST_TIMEOUT} ENVIRONMENT CSIM_WINDOW=0
                                               ENVIRONMENT_MODIFICATION FX_GLIDE_NUM_CHIPS=set:${chips})
    endforeach()
    # With the beam of the video unit, swaps with vsync wait for its retraces,
    # from the first one in grSstWinOpen on.
    gtest_discover_tests(csim_smoke_test TEST_PREFIX "Beam." DISCOVERY_MODE PRE_TEST
                         DISCOVERY_TIMEOUT 120
                         PROPERTIES TIMEOUT ${CSIM_TEST_TIMEOUT} ENVIRONMENT CSIM_WINDOW=0
                                    ENVIRONMENT_MODIFICATION CSIM_REFRESH=set:240)
endif()

# Unit tests of the texture decoders, built from their source file alone.
glide_add_gtest(csim_texture_compression_test
    SOURCES texture_compression_test.cpp ${CMAKE_SOURCE_DIR}/swlibs/csim/src/texture_compression.cpp
)
target_include_directories(csim_texture_compression_test PRIVATE ${CMAKE_SOURCE_DIR}/swlibs/csim/src)
target_compile_features(csim_texture_compression_test PRIVATE cxx_std_17)
