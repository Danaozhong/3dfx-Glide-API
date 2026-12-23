/**
 * @file
 * @brief 3dfx Rampage (SST2) register bitfields, address map and Command FIFO
 * packet definitions.
 *
 * Packet encodings (PK1, PK3, PK4, unit IDs) and core PE/SU bit positions are
 * verified against the December 2000 Rampage Windows 9x driver binary.
 */
#ifndef CSIM_RAMPAGE_SST2DEFS_H
#define CSIM_RAMPAGE_SST2DEFS_H

#include <cstddef>
#include <cstdint>

namespace csim_rampage {

// ---------------------------------------------------------------------------
// PCI IDs & Board Memory Map
// ---------------------------------------------------------------------------
constexpr std::uint16_t kVendorId3dfx = 0x121A;
constexpr std::uint16_t kDeviceIdRampage = 0x0010;

/// @brief Number of texture/combiner stages supported by Rampage.
constexpr std::size_t kNumTmuStages = 8;

/// @brief Number of CAM (linear-to-tiled translation) entries.
constexpr std::size_t kNumCamEntries = 16;

/// @brief Default simulated VRAM size (32 MB).
constexpr std::size_t kDefaultVramBytes = 32u * 1024u * 1024u;

/// @brief MMIO register block offsets inside BAR0.
constexpr std::uint32_t kIoRegsOffset  = 0x00000000u;
constexpr std::uint32_t kCmdRegsOffset = 0x00080000u;
constexpr std::uint32_t k2dRegsOffset  = 0x00100000u;
constexpr std::uint32_t k3dRegsOffset  = 0x00200000u;
constexpr std::uint32_t kMmioSize      = 0x00400000u;

// ---------------------------------------------------------------------------
// Command FIFO Packet Headers (verified from 3dfx32vx.dll)
// ---------------------------------------------------------------------------
constexpr std::uint32_t kPktTypeMask = 0x7u;
constexpr std::uint32_t kPkt0 = 0u;  // NOP / JSR / RET / JMP / MOP
constexpr std::uint32_t kPkt1 = 1u;  // Sequential register write
constexpr std::uint32_t kPkt2 = 2u;  // 2D register mask write
constexpr std::uint32_t kPkt3 = 3u;  // 3D vertex load & primitive draw
constexpr std::uint32_t kPkt4 = 4u;  // 3D register bitmask write
constexpr std::uint32_t kPkt5 = 5u;  // Direct memory write
constexpr std::uint32_t kPkt6 = 6u;  // AGP / DMA transfer
constexpr std::uint32_t kPkt7 = 7u;  // Sage geometry engine register write

// Unit IDs for PK1 / PK4 (verified: FBI=1, TMU_0=2)
constexpr std::uint32_t kUnitFbi  = 1u;
constexpr std::uint32_t kUnitTmu0 = 2u;
constexpr std::uint32_t kUnitTmu(std::uint32_t stage) { return kUnitTmu0 + stage; }

// PK1 fields: [2:0]=1, [11:4]=regIndex, [23:12]=nWords, [30:27]=unit, [31]=inc
constexpr std::uint32_t kPktRegBaseShift   = 4u;
constexpr std::uint32_t kPktRegBaseMask    = 0xFFu;
constexpr std::uint32_t kPkt1NWordsShift   = 12u;
constexpr std::uint32_t kPkt1NWordsMask    = 0xFFFu;
constexpr std::uint32_t kPkt1UnitShift     = 27u;
constexpr std::uint32_t kPkt1UnitMask      = 0xFu;
constexpr std::uint32_t kPkt1IncBit        = 1u << 31u;

constexpr std::uint32_t buildPkt1(std::uint32_t nWords, std::uint32_t unit,
                                  std::uint32_t regByteOffset, bool inc = true) {
  return (inc ? kPkt1IncBit : 0u) |
         ((unit & kPkt1UnitMask) << kPkt1UnitShift) |
         ((nWords & kPkt1NWordsMask) << kPkt1NWordsShift) |
         (((regByteOffset >> 2u) & kPktRegBaseMask) << kPktRegBaseShift) |
         kPkt1;
}

// PK4 fields: [2:0]=4, [11:4]=regIndex, [25:12]=regMask, [31:28]=unit
constexpr std::uint32_t kPkt4MaskShift = 12u;
constexpr std::uint32_t kPkt4MaskBits  = 0x3FFFu;
constexpr std::uint32_t kPkt4UnitShift = 28u;
constexpr std::uint32_t kPkt4UnitMask  = 0xFu;

constexpr std::uint32_t buildPkt4(std::uint32_t mask, std::uint32_t unit,
                                  std::uint32_t regByteOffset) {
  return ((unit & kPkt4UnitMask) << kPkt4UnitShift) |
         ((mask & kPkt4MaskBits) << kPkt4MaskShift) |
         (((regByteOffset >> 2u) & kPktRegBaseMask) << kPktRegBaseShift) |
         kPkt4;
}

// PK3 fields (verified from CMDFIFO_SIMPLE_TRI == 0x00440ec3):
//   [2:0]   = 3 (kPkt3)
//   [7:6]   = draw/primitive flags (0xC0 = triangle + draw ABC)
//   [11:9]  = load flags: LOAD_A (bit 9), LOAD_B (bit 10), LOAD_C (bit 11)
//   [12]    = LOAD_D (bit 12)
//   [17:15] = vertex index A
//   [20:18] = vertex index B
//   [23:21] = vertex index C
//   [26:24] = vertex index D
constexpr std::uint32_t kPkt3DrawAbc     = 1u << 6u;
constexpr std::uint32_t kPkt3Triangle    = 1u << 7u;
constexpr std::uint32_t kPkt3DrawCbd     = 1u << 8u;
constexpr std::uint32_t kPkt3LoadA       = 1u << 9u;
constexpr std::uint32_t kPkt3LoadB       = 1u << 10u;
constexpr std::uint32_t kPkt3LoadC       = 1u << 11u;
constexpr std::uint32_t kPkt3LoadD       = 1u << 12u;
constexpr std::uint32_t kPkt3IdxAShift   = 15u;
constexpr std::uint32_t kPkt3IdxBShift   = 18u;
constexpr std::uint32_t kPkt3IdxCShift   = 21u;
constexpr std::uint32_t kPkt3IdxDShift   = 24u;
constexpr std::uint32_t kPkt3IdxMask     = 0x7u;

constexpr std::uint32_t buildPkt3(std::uint32_t idxA, std::uint32_t idxB,
                                  std::uint32_t idxC, std::uint32_t idxD,
                                  std::uint32_t loadFlags, std::uint32_t primType,
                                  std::uint32_t drawFlags) {
  return ((idxA & kPkt3IdxMask) << kPkt3IdxAShift) |
         ((idxB & kPkt3IdxMask) << kPkt3IdxBShift) |
         ((idxC & kPkt3IdxMask) << kPkt3IdxCShift) |
         ((idxD & kPkt3IdxMask) << kPkt3IdxDShift) |
         loadFlags | primType | drawFlags | kPkt3;
}

constexpr std::uint32_t kPkt3SimpleTri =
    buildPkt3(0, 1, 2, 0, kPkt3LoadA | kPkt3LoadB | kPkt3LoadC,
              kPkt3Triangle, kPkt3DrawAbc);
static_assert(kPkt3SimpleTri == 0x00440EC3u, "kPkt3SimpleTri must match 3dfx32vx.dll");

// MOP (Memory Operation / Stall / Flush / Swap) packet (PK0 with MOP opcode)
constexpr std::uint32_t kMopFlushPcache  = 1u << 3u;
constexpr std::uint32_t kMopFlushTcache  = 1u << 4u;
constexpr std::uint32_t kMopStall3d      = 1u << 5u;
constexpr std::uint32_t kMopQueueSwap    = 1u << 6u;

// ---------------------------------------------------------------------------
// Setup Unit (suMode, suParamMask, suClip*)
// ---------------------------------------------------------------------------
constexpr std::uint32_t kSuEnW           = 1u << 0u;  // Vertex includes W (1/w)
constexpr std::uint32_t kSuEnZ           = 1u << 1u;  // Vertex includes Z
constexpr std::uint32_t kSuPackedRgb     = 1u << 2u;  // Packed ARGB dword instead of float R,G,B,A
constexpr std::uint32_t kSuCullEnable    = 1u << 7u;  // Verified from cullMode()
constexpr std::uint32_t kSuCullSign      = 1u << 8u;  // Verified from cullMode() (0=CCW, 1=CW)

// suParamMask: 4 bits per TMU stage (RGB, A, ST, Q)
constexpr std::uint32_t kSuParamRgb(std::uint32_t stage) { return 1u << (stage * 4u + 0u); }
constexpr std::uint32_t kSuParamA(std::uint32_t stage)   { return 1u << (stage * 4u + 1u); }
constexpr std::uint32_t kSuParamSt(std::uint32_t stage)  { return 1u << (stage * 4u + 2u); }
constexpr std::uint32_t kSuParamQ(std::uint32_t stage)   { return 1u << (stage * 4u + 3u); }

// Clip rect packing: [11:0]=min, [27:16]=max
constexpr std::uint32_t kClipMinShift = 0u;
constexpr std::uint32_t kClipMaxShift = 16u;
constexpr std::uint32_t kClipMask     = 0xFFFu;
constexpr std::uint32_t packClipRange(std::uint32_t lo, std::uint32_t hi) {
  return ((lo & kClipMask) << kClipMinShift) | ((hi & kClipMask) << kClipMaxShift);
}

// ---------------------------------------------------------------------------
// Pixel Engine (peFbzMode, peAlphaTest, peAlphaMode, peBufferSize)
// ---------------------------------------------------------------------------
// peFbzMode (bits 0, 1, 5, 23 verified from d3rstate.c disassembly)
constexpr std::uint32_t kPeEnDepthTest   = 1u << 0u;
constexpr std::uint32_t kPeDepthIsZ      = 1u << 1u;  // 1=Z, 0=W
constexpr std::uint32_t kPeDepthFuncShift = 2u;       // 3-bit compare func [4:2]
constexpr std::uint32_t kPeDepthFuncMask  = 0x7u;
constexpr std::uint32_t kPeEnDither      = 1u << 5u;
constexpr std::uint32_t kPeEnColorWr     = 1u << 22u;
constexpr std::uint32_t kPeEnDepthWr     = 1u << 23u;
constexpr std::uint32_t kPeFbFormatShift = 24u;       // 0=RGB565, 1=ARGB8888
constexpr std::uint32_t kPeFbFormatMask  = 0x3u;
constexpr std::uint32_t kPeFbRgb565      = 0u;
constexpr std::uint32_t kPeFbArgb8888    = 1u;

// Compare functions (shared by depth and alpha test)
enum class CompareFunc : std::uint32_t {
  Never = 0,
  Less = 1,
  Equal = 2,
  LessEqual = 3,
  Greater = 4,
  NotEqual = 5,
  GreaterEqual = 6,
  Always = 7,
};

// peAlphaTest (bits 0, 16, and ref shifts 8/24 verified from alphaTestEnable/alphaRef)
constexpr std::uint32_t kPeEnAlphaColorTest = 1u << 0u;
constexpr std::uint32_t kPeAlphaFuncShift   = 1u;     // 3-bit compare func [3:1]
constexpr std::uint32_t kPeAlphaRefShift    = 8u;     // 8-bit reference [15:8]
constexpr std::uint32_t kPeEnAlphaDepthTest = 1u << 16u;

// peAlphaMode (bit 0 verified from alphaBlendEnable)
constexpr std::uint32_t kPeEnAlphaBlend   = 1u << 0u;
constexpr std::uint32_t kPeSrcBlendShift  = 4u;       // 4-bit blend factor [7:4]
constexpr std::uint32_t kPeDstBlendShift  = 8u;       // 4-bit blend factor [11:8]
constexpr std::uint32_t kPeBlendMask      = 0xFu;

enum class BlendFactor : std::uint32_t {
  Zero = 0,
  One = 1,
  SrcAlpha = 2,
  InvSrcAlpha = 3,
  DstAlpha = 4,
  InvDstAlpha = 5,
  SrcColor = 6,
  InvSrcColor = 7,
  DstColor = 8,
  InvDstColor = 9,
};

// peBufferSize: [11:0]=width, [27:16]=height
constexpr std::uint32_t packBufferSize(std::uint32_t width, std::uint32_t height) {
  return (width & 0xFFFu) | ((height & 0xFFFu) << 16u);
}

// ---------------------------------------------------------------------------
// Texture & Combiner Unit (taControl, taTcu*, taCcu*)
// ---------------------------------------------------------------------------
// taControl: [2:0] = numStages - 1 (0..7)
constexpr std::uint32_t kTaNumTmusShift = 0u;
constexpr std::uint32_t kTaNumTmusMask  = 0x7u;
constexpr std::uint32_t kTaRecPushShift = 8u;
constexpr std::uint32_t kTaRecPopShift  = 16u;

/// @brief Combiner input selector for Rampage's (A + B) * C + D units.
enum class CombineInput : std::uint32_t {
  Zero = 0,      ///< 0.0
  Iter = 1,      ///< Iterated vertex color / alpha (CITER / AITER)
  Tex = 2,       ///< Current stage sampled texel (CTEX / ATEX)
  Prev = 3,      ///< Previous stage CCU output (CPREV / APREV)
  Tcu = 4,       ///< Current stage TCU output (CTCU / ATCU)
  Const0 = 5,    ///< Stage constant 0 (taColorAR0 / taColorGB0)
  Const1 = 6,    ///< Stage constant 1 (taColorAR1 / taColorGB1)
  One = 7,       ///< 1.0
};

/// @brief Input modifier applied before (A + B) * C + D.
enum class CombineMod : std::uint32_t {
  None = 0,        ///< x
  OneMinus = 1,    ///< 1 - x
  Negate = 2,      ///< -x
  MinusHalf = 3,   ///< x - 0.5
};

// Bit layout of taTcuColor / taTcuAlpha / taCcuColor / taCcuAlpha:
//   [2:0]   = A input,  [4:3]   = A mod
//   [7:5]   = B input,  [9:8]   = B mod
//   [12:10] = C input,  [14:13] = C mod
//   [18:16] = D input,  [20:19] = D mod   (D=Iter -> 0x00010000, matches CCC(0,0,0,CITER))
//   [21]    = clamp output to [0, 1]
constexpr std::uint32_t packCombiner(CombineInput a, CombineInput b,
                                     CombineInput c, CombineInput d,
                                     CombineMod aMod = CombineMod::None,
                                     CombineMod bMod = CombineMod::None,
                                     CombineMod cMod = CombineMod::None,
                                     CombineMod dMod = CombineMod::None,
                                     bool clamp = true) {
  return (static_cast<std::uint32_t>(a) << 0u) |
         (static_cast<std::uint32_t>(aMod) << 3u) |
         (static_cast<std::uint32_t>(b) << 5u) |
         (static_cast<std::uint32_t>(bMod) << 8u) |
         (static_cast<std::uint32_t>(c) << 10u) |
         (static_cast<std::uint32_t>(cMod) << 13u) |
         (static_cast<std::uint32_t>(d) << 16u) |
         (static_cast<std::uint32_t>(dMod) << 19u) |
         (clamp ? (1u << 21u) : 0u);
}

// taMode texture format & filter fields
constexpr std::uint32_t kTaEnTexture     = 1u << 0u;
constexpr std::uint32_t kTaFormatShift   = 1u;
constexpr std::uint32_t kTaFormatMask    = 0xFu;
constexpr std::uint32_t kTaBilinear      = 1u << 8u;
constexpr std::uint32_t kTaClampS        = 1u << 9u;
constexpr std::uint32_t kTaClampT        = 1u << 10u;

enum class TexFormat : std::uint32_t {
  Rgb565 = 0,
  Argb1555 = 1,
  Argb4444 = 2,
  Argb8888 = 3,
};

// taLMS: [3:0] = log2(width), [7:4] = log2(height)
constexpr std::uint32_t packTaLms(std::uint32_t log2W, std::uint32_t log2H) {
  return (log2W & 0xFu) | ((log2H & 0xFu) << 4u);
}

}  // namespace csim_rampage

#endif  // CSIM_RAMPAGE_SST2DEFS_H
