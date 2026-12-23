# Standalone functional simulator of the 3dfx Rampage (SST2) GPU.
#
# Independent of Glide3x/h3 headers so it can be unit-tested directly in CI
# and wrapped by a PC emulator (e.g. 86Box/PCem) or a future driver backend.

add_library(csim_rampage STATIC
    src/board.cpp
    src/chip.cpp
    src/combiner.cpp
    src/rasterizer.cpp
)
target_compile_features(csim_rampage PUBLIC cxx_std_17)
set_target_properties(csim_rampage PROPERTIES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(csim_rampage PUBLIC include)
