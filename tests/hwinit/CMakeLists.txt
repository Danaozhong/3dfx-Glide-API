glide_add_gtest(hwinit_test
    SOURCES
        bios_config_test.cpp
        boot_test.cpp
        map_test.cpp
    LIBRARIES voodoo_hwinit
)

# hwcmap.h is a header of minihwc, which is not a library.
target_include_directories(hwinit_test PRIVATE ${CMAKE_SOURCE_DIR}/glide3x/h5/minihwc)
