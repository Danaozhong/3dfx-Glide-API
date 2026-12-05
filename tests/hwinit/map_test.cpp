#include <gtest/gtest.h>

#include <h3defs.h>

#include "hwcmap.h"

namespace {

// The highest offset of a tiled colour buffer of a 16 MB card, which lies
// beyond 16 MB: every pixel row takes 8 KB in the tiled LFB address space.
constexpr FxU32 kHighestTiledLfbOffset = 0x1000000 + 0x1fff;

class MapSizeTest : public ::testing::TestWithParam<FxBool> {};

}  // namespace

TEST_P(MapSizeTest, MapsTheRegistersAndTheFrameBufferWith32MB)
{
    EXPECT_EQ(0x2000000u, hwcMapRangeSize(0, GetParam()));
    EXPECT_EQ(0x2000000u, hwcMapRangeSize(1, GetParam()));
}

// The frame buffer of a 16 MB card is accessed beyond 16 MB. The next mapping
// is directly behind the one of the frame buffer, so an access beyond its end
// writes to the registers.
TEST_P(MapSizeTest, CoversTheTiledFrameBufferOfA16MBCard)
{
    EXPECT_GT(hwcMapRangeSize(1, GetParam()), kHighestTiledLfbOffset);
}

// The 3D LFB window of Glide begins at SST_LFB_OFFSET in the registers.
TEST_P(MapSizeTest, CoversThe3dLfbWindow)
{
    EXPECT_GT(hwcMapRangeSize(0, GetParam()), static_cast<FxU32>(SST_LFB_OFFSET));
}

TEST_P(MapSizeTest, MapsTheRomWith16MB)
{
    EXPECT_EQ(0x1000000u, hwcMapRangeSize(3, GetParam()));
}

TEST_P(MapSizeTest, MapsNothingForAnUnknownRegister)
{
    EXPECT_EQ(0u, hwcMapRangeSize(4, GetParam()));
}

INSTANTIATE_TEST_SUITE_P(Chips, MapSizeTest, ::testing::Values(FXFALSE, FXTRUE));

// BAR 2 keeps its size per chip.
TEST(MapSize, MapsBar2With16MBOnABansheeAnd32MBOnAVoodoo4)
{
    EXPECT_EQ(0x1000000u, hwcMapRangeSize(2, FXFALSE));
    EXPECT_EQ(0x2000000u, hwcMapRangeSize(2, FXTRUE));
}
