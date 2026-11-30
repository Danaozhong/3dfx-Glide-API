glide_add_gtest(bios_config_test
    SOURCES
        bios_config_test.cpp
        ${CMAKE_SOURCE_DIR}/glide3x/h5/minihwc/hwcbios.c
)
target_include_directories(bios_config_test PRIVATE
    ${CMAKE_SOURCE_DIR}/glide3x/h5/minihwc
    ${CMAKE_SOURCE_DIR}/swlibs/fxmisc
)
