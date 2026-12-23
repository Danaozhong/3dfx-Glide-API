#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "board.h"

namespace csim_rampage {
namespace {

std::uint32_t floatBits(float f) {
  std::uint32_t u = 0;
  std::memcpy(&u, &f, sizeof(u));
  return u;
}

class RampageSimTest : public ::testing::Test {
protected:
  static constexpr std::uint32_t kWidth = 32;
  static constexpr std::uint32_t kHeight = 32;
  static constexpr std::uint32_t kFifoOffset = 0x00000000u;
  static constexpr std::uint32_t kFifoSize = 0x00010000u;
  static constexpr std::uint32_t kColorBufOffset = 0x00020000u;
  static constexpr std::uint32_t kAuxBufOffset = 0x00040000u;
  static constexpr std::uint32_t kTexOffset = 0x00060000u;

  void SetUp() override {
    ASSERT_TRUE(board_.create(1u * 1024u * 1024u));
    ASSERT_TRUE(board_.initCmdFifo(kFifoOffset, kFifoSize));

    // Configure 32x32 ARGB8888 color buffer and 16-bit Z buffer via PK1 packets.
    const std::uint32_t initPkts[] = {
        buildPkt1(3, kUnitFbi, offsetof(Sst2Regs, peColBufferAddr)),
        kColorBufOffset,
        kAuxBufOffset,
        packBufferSize(kWidth, kHeight),
        buildPkt1(1, kUnitFbi, offsetof(Sst2Regs, peFbzMode)),
        kPeEnColorWr | (kPeFbArgb8888 << kPeFbFormatShift),
        buildPkt1(1, kUnitFbi, offsetof(Sst2Regs, taControl)),
        0u,  // 1 stage (TMU0)
        // Default combiner: pass iterated color & alpha straight through CCU (D = Iter).
        buildPkt4(0x1Bu, kUnitTmu0, offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taTcuColor)),
        packCombiner(CombineInput::Zero, CombineInput::Zero, CombineInput::Zero, CombineInput::Zero),
        packCombiner(CombineInput::Zero, CombineInput::Zero, CombineInput::Zero, CombineInput::Zero),
        packCombiner(CombineInput::Zero, CombineInput::Zero, CombineInput::Zero, CombineInput::Iter),
        packCombiner(CombineInput::Zero, CombineInput::Zero, CombineInput::Zero, CombineInput::Iter),
    };
    board_.submitFifo(initPkts, sizeof(initPkts) / sizeof(initPkts[0]));
  }

  std::uint32_t pixelAt(std::uint32_t x, std::uint32_t y) const {
    return board_.vramRead32(kColorBufOffset + (y * kWidth + x) * 4u);
  }

  Board board_;
};

TEST(RampagePacketEncodingTest, MatchesDriverBinaryConstants) {
  // Exact header values extracted from 3dfx32vx.dll (clear3D).
  EXPECT_EQ(buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, peStencil)), 0x880029B1u);
  EXPECT_EQ(buildPkt1(1, kUnitTmu0, offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taMode)),
            0x90001C11u);
  EXPECT_EQ(buildPkt4(0x1Fu, kUnitTmu0, offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taTcuColor)),
            0x2001FCA4u);
  EXPECT_EQ(kPkt3SimpleTri, 0x00440EC3u);
}

TEST_F(RampageSimTest, DrawsSolidTriangleAndSwaps) {
  const std::uint32_t cmds[] = {
      buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, suMode)),
      kSuPackedRgb,
      kSuParamRgb(0) | kSuParamA(0),
      kPkt3SimpleTri,
      floatBits(2.0f),  floatBits(2.0f),  0xFFFF0000u,  // A: red
      floatBits(28.0f), floatBits(2.0f),  0xFFFF0000u,  // B: red
      floatBits(2.0f),  floatBits(28.0f), 0xFFFF0000u,  // C: red
      kMopQueueSwap,
  };
  board_.submitFifo(cmds, sizeof(cmds) / sizeof(cmds[0]));

  EXPECT_EQ(board_.stats().trianglesSubmitted, 1u);
  EXPECT_EQ(board_.stats().swaps, 1u);
  EXPECT_EQ(pixelAt(5, 5), 0xFFFF0000u);   // Inside triangle
  EXPECT_EQ(pixelAt(25, 25), 0x00000000u); // Outside triangle

  ASSERT_TRUE(board_.chip().hasSwappedImage());
  EXPECT_EQ(board_.chip().imageWidth(), kWidth);
  EXPECT_EQ(board_.chip().imageHeight(), kHeight);
  EXPECT_EQ(board_.chip().imagePixels()[5 * kWidth + 5], 0xFFFF0000u);
}

TEST_F(RampageSimTest, Pkt3VertexCacheDrawsQuadWithFourVertices) {
  const std::uint32_t quadPkt =
      buildPkt3(0, 1, 2, 3,
                kPkt3LoadA | kPkt3LoadB | kPkt3LoadC | kPkt3LoadD,
                kPkt3Triangle, kPkt3DrawAbc | kPkt3DrawCbd);
  const std::uint32_t cmds[] = {
      buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, suMode)),
      kSuPackedRgb,
      kSuParamRgb(0) | kSuParamA(0),
      quadPkt,
      floatBits(4.0f),  floatBits(4.0f),  0xFF00FF00u,  // 0: top-left
      floatBits(20.0f), floatBits(4.0f),  0xFF00FF00u,  // 1: top-right
      floatBits(4.0f),  floatBits(20.0f), 0xFF00FF00u,  // 2: bottom-left
      floatBits(20.0f), floatBits(20.0f), 0xFF00FF00u,  // 3: bottom-right
  };
  board_.submitFifo(cmds, sizeof(cmds) / sizeof(cmds[0]));

  EXPECT_EQ(board_.stats().trianglesSubmitted, 2u);
  EXPECT_EQ(pixelAt(6, 6), 0xFF00FF00u);    // First triangle (ABC)
  EXPECT_EQ(pixelAt(18, 18), 0xFF00FF00u);  // Second triangle (CBD)
  EXPECT_EQ(pixelAt(2, 2), 0x00000000u);    // Outside quad
}

TEST_F(RampageSimTest, DepthTestOccludesFarTriangle) {
  // Clear Z buffer to max depth (0xFFFF).
  for (std::uint32_t i = 0; i < kWidth * kHeight; ++i) {
    board_.vramWrite16(kAuxBufOffset + i * 2u, 0xFFFFu);
  }

  const std::uint32_t fbzWithDepth =
      kPeEnColorWr | (kPeFbArgb8888 << kPeFbFormatShift) |
      kPeEnDepthTest | kPeDepthIsZ | kPeEnDepthWr |
      (static_cast<std::uint32_t>(CompareFunc::Less) << kPeDepthFuncShift);

  const std::uint32_t cmds[] = {
      buildPkt1(1, kUnitFbi, offsetof(Sst2Regs, peFbzMode)),
      fbzWithDepth,
      buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, suMode)),
      kSuEnZ | kSuPackedRgb,
      kSuParamRgb(0) | kSuParamA(0),
      // Near green triangle at z = 0.25
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  floatBits(0.25f), 0xFF00FF00u,
      floatBits(32.0f), floatBits(0.0f),  floatBits(0.25f), 0xFF00FF00u,
      floatBits(0.0f),  floatBits(32.0f), floatBits(0.25f), 0xFF00FF00u,
      // Far blue triangle at z = 0.75 (should be rejected by depth test)
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  floatBits(0.75f), 0xFF0000FFu,
      floatBits(32.0f), floatBits(0.0f),  floatBits(0.75f), 0xFF0000FFu,
      floatBits(0.0f),  floatBits(32.0f), floatBits(0.75f), 0xFF0000FFu,
  };
  board_.submitFifo(cmds, sizeof(cmds) / sizeof(cmds[0]));

  EXPECT_EQ(pixelAt(8, 8), 0xFF00FF00u);
  EXPECT_GT(board_.stats().pixelsDepthFailed, 0u);
}

TEST_F(RampageSimTest, AlphaTestAndAlphaBlend) {
  // Draw opaque blue background first.
  const std::uint32_t bg[] = {
      buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, suMode)),
      kSuPackedRgb,
      kSuParamRgb(0) | kSuParamA(0),
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  0xFF0000FFu,
      floatBits(32.0f), floatBits(0.0f),  0xFF0000FFu,
      floatBits(0.0f),  floatBits(32.0f), 0xFF0000FFu,
  };
  board_.submitFifo(bg, sizeof(bg) / sizeof(bg[0]));
  EXPECT_EQ(pixelAt(5, 5), 0xFF0000FFu);

  // Enable alpha test (> 0x40) and 50/50 src-alpha blending.
  const std::uint32_t alphaTest =
      kPeEnAlphaColorTest |
      (static_cast<std::uint32_t>(CompareFunc::Greater) << kPeAlphaFuncShift) |
      (0x40u << kPeAlphaRefShift);
  const std::uint32_t alphaBlend =
      kPeEnAlphaBlend |
      (static_cast<std::uint32_t>(BlendFactor::SrcAlpha) << kPeSrcBlendShift) |
      (static_cast<std::uint32_t>(BlendFactor::InvSrcAlpha) << kPeDstBlendShift);

  const std::uint32_t fg[] = {
      buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, peAlphaTest)),
      alphaTest,
      alphaBlend,
      // Low alpha (0x20): fails alpha test, pixel stays blue.
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  0x20FF0000u,
      floatBits(32.0f), floatBits(0.0f),  0x20FF0000u,
      floatBits(0.0f),  floatBits(32.0f), 0x20FF0000u,
  };
  board_.submitFifo(fg, sizeof(fg) / sizeof(fg[0]));
  EXPECT_EQ(pixelAt(5, 5), 0xFF0000FFu);
  EXPECT_GT(board_.stats().pixelsAlphaFailed, 0u);

  // ~50% alpha red (0x80): passes alpha test and blends with blue -> purple.
  const std::uint32_t blendTri[] = {
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  0x80FF0000u,
      floatBits(32.0f), floatBits(0.0f),  0x80FF0000u,
      floatBits(0.0f),  floatBits(32.0f), 0x80FF0000u,
  };
  board_.submitFifo(blendTri, sizeof(blendTri) / sizeof(blendTri[0]));
  const std::uint32_t px = pixelAt(5, 5);
  const std::uint32_t r = (px >> 16u) & 0xFFu;
  const std::uint32_t b = px & 0xFFu;
  EXPECT_NEAR(r, 128u, 2u);
  EXPECT_NEAR(b, 127u, 2u);
}

TEST_F(RampageSimTest, MultiStageCombinerTextureAndConstantAdd) {
  // Upload a 2x2 solid grey (0xFF808080) ARGB8888 texture at kTexOffset.
  for (std::uint32_t i = 0; i < 4; ++i) {
    board_.vramWrite32(kTexOffset + i * 4u, 0xFF808080u);
  }

  // Stage 0: CCU = CTEX * CITER  (grey * red = half-red)
  // Stage 1: CCU = CPREV + C0    (half-red + constant green 0x00008000 = half-red + half-green)
  const std::uint32_t setup[] = {
      buildPkt1(1, kUnitFbi, offsetof(Sst2Regs, taControl)),
      1u,  // 2 stages (TMU0 + TMU1)
      // TMU0 texture setup
      buildPkt1(2, kUnitTmu0, offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taMode)),
      kTaEnTexture | (static_cast<std::uint32_t>(TexFormat::Argb8888) << kTaFormatShift),
      packTaLms(1, 1),  // 2x2
      buildPkt1(1, kUnitTmu0, offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taBaseAddr0)),
      kTexOffset,
      buildPkt1(1, kUnitTmu0, offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taCcuColor)),
      packCombiner(CombineInput::Tex, CombineInput::Zero, CombineInput::Iter, CombineInput::Zero),
      // TMU1 constant C0 = (R=0, G=0x80, B=0, A=0xFF) and CCU = CPREV * 1 + C0
      buildPkt1(2, kUnitTmu(1), offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taColorAR0)),
      0x00FF0000u,  // A=0xFF, R=0x00
      0x00800000u,  // G=0x80, B=0x00
      buildPkt1(2, kUnitTmu(1), offsetof(Sst2Regs, tmu) + offsetof(Sst2TmuRegs, taCcuColor)),
      packCombiner(CombineInput::Prev, CombineInput::Zero, CombineInput::One, CombineInput::Const0),
      packCombiner(CombineInput::Zero, CombineInput::Zero, CombineInput::Zero, CombineInput::One),
      // Vertex format: packed RGB0 + ST0
      buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, suMode)),
      kSuPackedRgb,
      kSuParamRgb(0) | kSuParamA(0) | kSuParamSt(0),
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  0xFFFF0000u, floatBits(0.0f), floatBits(0.0f),
      floatBits(32.0f), floatBits(0.0f),  0xFFFF0000u, floatBits(1.0f), floatBits(0.0f),
      floatBits(0.0f),  floatBits(32.0f), 0xFFFF0000u, floatBits(0.0f), floatBits(1.0f),
  };
  board_.submitFifo(setup, sizeof(setup) / sizeof(setup[0]));

  const std::uint32_t px = pixelAt(6, 6);
  EXPECT_NEAR((px >> 16u) & 0xFFu, 128u, 2u);  // R = 0.5 * 1.0
  EXPECT_NEAR((px >> 8u) & 0xFFu, 128u, 2u);   // G = 0.0 + 0.5
  EXPECT_EQ(px & 0xFFu, 0u);                   // B = 0
}

TEST_F(RampageSimTest, ClipRectAndBackfaceCulling) {
  const std::uint32_t cmds[] = {
      buildPkt1(1, kUnitFbi, offsetof(Sst2Regs, suClipMinXMaxX[0])),
      packClipRange(10, 20),
      buildPkt1(1, kUnitFbi, offsetof(Sst2Regs, suClipMinYMaxY[0])),
      packClipRange(10, 20),
      buildPkt1(1, kUnitFbi, offsetof(Sst2Regs, suClipEnables)),
      1u,
      buildPkt1(2, kUnitFbi, offsetof(Sst2Regs, suMode)),
      kSuPackedRgb | kSuCullEnable | kSuCullSign,  // Cull positive area
      kSuParamRgb(0) | kSuParamA(0),
      // Positive-area triangle -> should be culled
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  0xFFFFFFFFu,
      floatBits(0.0f),  floatBits(32.0f), 0xFFFFFFFFu,
      floatBits(32.0f), floatBits(0.0f),  0xFFFFFFFFu,
      // Negative-area triangle -> drawn only inside [10..20, 10..20]
      kPkt3SimpleTri,
      floatBits(0.0f),  floatBits(0.0f),  0xFFFFFFFFu,
      floatBits(32.0f), floatBits(0.0f),  0xFFFFFFFFu,
      floatBits(0.0f),  floatBits(32.0f), 0xFFFFFFFFu,
  };
  board_.submitFifo(cmds, sizeof(cmds) / sizeof(cmds[0]));

  EXPECT_EQ(board_.stats().trianglesSubmitted, 2u);
  EXPECT_EQ(board_.stats().trianglesCulled, 1u);
  EXPECT_EQ(pixelAt(5, 5), 0x00000000u);    // Clipped out
  EXPECT_EQ(pixelAt(12, 12), 0xFFFFFFFFu);  // Inside clip rect
}

}  // namespace
}  // namespace csim_rampage
