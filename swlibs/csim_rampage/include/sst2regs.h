/**
 * @file
 * @brief Clean-room 3dfx Rampage (SST2) register block layouts.
 *
 * Byte offsets and sizes match the SST2 hardware register structs observed in
 * the December 2000 Rampage Windows 9x driver.
 */
#ifndef CSIM_RAMPAGE_SST2REGS_H
#define CSIM_RAMPAGE_SST2REGS_H

#include <cstddef>
#include <cstdint>

namespace csim_rampage {

using Reg32 = std::uint32_t;

/// @brief PCI / I/O / PLL / SLI control registers (size 0x0e0).
struct Sst2IORegs {
  Reg32 status;            // 0x000
  Reg32 pciInit0;          // 0x004
  Reg32 sipMonitor;        // 0x008
  Reg32 reservedZ;         // 0x00c
  Reg32 miscInit0;         // 0x010
  Reg32 miscInit1;         // 0x014
  Reg32 dramInit0;         // 0x018
  Reg32 dramInit1;         // 0x01c
  Reg32 agpInit0;          // 0x020
  Reg32 vgaInit0;          // 0x024
  Reg32 vgaInit1;          // 0x028
  Reg32 addr2d3d;          // 0x02c
  Reg32 cmd2d3d;           // 0x030
  Reg32 pllCtrl0;          // 0x034
  Reg32 pllCtrl1;          // 0x038
  Reg32 pllCtrl2;          // 0x03c
  Reg32 intrCtrl;          // 0x040
  Reg32 intrMask;          // 0x044
  Reg32 reserved[2];       // 0x048
  Reg32 gpio;              // 0x050
  Reg32 vgaCrtc2;          // 0x054
  Reg32 imatchCrtl;        // 0x058
  Reg32 dramInit2;         // 0x05c
  Reg32 dramInit3;         // 0x060
  Reg32 timerReg;          // 0x064
  Reg32 sliInit;           // 0x068
  Reg32 sliConfig;         // 0x06c
  Reg32 sliBroadcast;      // 0x070
  Reg32 reservedZZ[15];    // 0x074
  Reg32 vgaRegister[12];   // 0x0b0
};

/// @brief Command FIFO state registers (size 0x024).
struct Sst2CmdFifo {
  Reg32 baseAddr;          // 0x000
  Reg32 aMin;              // 0x004
  Reg32 aMax;              // 0x008
  Reg32 holeCount;         // 0x00c
  Reg32 holeInt;           // 0x010
  Reg32 baseSize;          // 0x014
  Reg32 bump;              // 0x018
  Reg32 readPtr;           // 0x01c
  Reg32 depth;             // 0x020
};

/// @brief Linear-to-tiled address translation entry (size 0x010).
struct Sst2CAMEntry {
  Reg32 baseAddress;       // 0x000
  Reg32 endAddress;        // 0x004
  Reg32 physicalBase;      // 0x008
  Reg32 strideState;       // 0x00c
};

/// @brief Command / CAM / performance counter registers (size 0x578).
struct Sst2CRegs {
  Sst2CmdFifo cmdFifo;     // 0x000
  Reg32 swapCount;         // 0x024
  Reg32 cmdSLIConfig;      // 0x028
  Reg32 idleIntTimerReset; // 0x02c
  Reg32 idleIntTimer;      // 0x030
  Reg32 debugJSR;          // 0x034
  Reg32 cmdPoll;           // 0x038
  Reg32 cmdDebugRdPtr;     // 0x03c
  Reg32 reservedA[48];     // 0x040
  Reg32 damData;           // 0x100
  Reg32 damStopCtrl;       // 0x104
  Reg32 damShiftCtrl;      // 0x108
  Reg32 damStepCtrl;       // 0x10c
  Reg32 sbiRamAcc;         // 0x110
  Reg32 sbiPulseRd;        // 0x114
  Reg32 sbiPulseWr;        // 0x118
  Reg32 reservedB[121];    // 0x11c
  Reg32 stats[17];         // 0x300 (Sst2Stats)
  Reg32 cmdError;          // 0x344
  Reg32 perfCE;            // 0x348
  Reg32 perfPE;            // 0x34c
  Reg32 perfWX;            // 0x350
  Reg32 reservedC[43];     // 0x354
  Sst2CAMEntry cam[16];    // 0x400
  Reg32 camStatus;         // 0x500
  Reg32 reservedD[15];     // 0x504
  Reg32 pciStats[14];      // 0x540 (Sst2PCIStats)
};

/// @brief Per-stage Texture / Combiner Unit registers (size 0x058).
struct Sst2TmuRegs {
  Reg32 taMode;            // 0x000 (0x304 in Sst2Regs)
  Reg32 taLMS;             // 0x004 (0x308)
  Reg32 taShiftBias;       // 0x008 (0x30c)
  Reg32 taDetail;          // 0x00c (0x310)
  Reg32 taNPT;             // 0x010 (0x314)
  Reg32 taBaseAddr0;       // 0x014 (0x318)
  Reg32 taBaseAddr1;       // 0x018 (0x31c)
  Reg32 taBaseAddr2;       // 0x01c (0x320)
  Reg32 taBaseAddr3;       // 0x020 (0x324)
  Reg32 taTcuColor;        // 0x024 (0x328)
  Reg32 taTcuAlpha;        // 0x028 (0x32c)
  Reg32 taCcuControl;      // 0x02c (0x330)
  Reg32 taCcuColor;        // 0x030 (0x334)
  Reg32 taCcuAlpha;        // 0x034 (0x338)
  Reg32 taTexChromaKey;    // 0x038 (0x33c)
  Reg32 taTexChromaRange;  // 0x03c (0x340)
  Reg32 taChromaKey;       // 0x040 (0x344)
  Reg32 taChromaRange;     // 0x044 (0x348)
  Reg32 taColorAR0;        // 0x048 (0x34c)
  Reg32 taColorGB0;        // 0x04c (0x350)
  Reg32 taColorAR1;        // 0x050 (0x354)
  Reg32 taColorGB1;        // 0x054 (0x358)
};

/// @brief Rampage 3D pipeline registers (size 0x364).
struct Sst2Regs {
  Reg32 mopCMD;            // 0x000
  Reg32 yLine;             // 0x004
  Reg32 leftOverlayBuf;    // 0x008
  Reg32 rightOverlayBuf;   // 0x00c
  Reg32 vpW;               // 0x010
  Reg32 vpX;               // 0x014
  Reg32 vpY;               // 0x018
  Reg32 vpZ;               // 0x01c
  Reg32 vpR;               // 0x020
  Reg32 vpG;               // 0x024
  Reg32 vpB;               // 0x028
  Reg32 vpA;               // 0x02c
  Reg32 vpS;               // 0x030
  Reg32 vpT;               // 0x034
  Reg32 vpQ;               // 0x038
  Reg32 vpARGB;            // 0x03c
  Reg32 vpMode;            // 0x040
  Reg32 vpSizeX;           // 0x044
  Reg32 vpCenterX;         // 0x048
  Reg32 vpSizeY;           // 0x04c
  Reg32 vpCenterY;         // 0x050
  Reg32 vpSizeZ;           // 0x054
  Reg32 vpCenterZ;         // 0x058
  Reg32 reservedB;         // 0x05c
  Reg32 vpSTscale0;        // 0x060
  Reg32 vpSTscale1;        // 0x064
  Reg32 reservedC[2];      // 0x068
  Reg32 suMode;            // 0x070
  Reg32 suParamMask;       // 0x074
  Reg32 reservedD[2];      // 0x078
  Reg32 suClipMinXMaxX[8]; // 0x080
  Reg32 suClipMinYMaxY[8]; // 0x0a0
  Reg32 suClipEnables;     // 0x0c0
  Reg32 suLineWidth;       // 0x0c4
  Reg32 reserved;          // 0x0c8
  Reg32 suDrawCmd;         // 0x0cc
  Reg32 suOow;             // 0x0d0
  Reg32 suXow;             // 0x0d4
  Reg32 suYow;             // 0x0d8
  Reg32 suZow;             // 0x0dc
  Reg32 suR;               // 0x0e0
  Reg32 suG;               // 0x0e4
  Reg32 suB;               // 0x0e8
  Reg32 suA;               // 0x0ec
  Reg32 suSow;             // 0x0f0
  Reg32 suTow;             // 0x0f4
  Reg32 suQow;             // 0x0f8
  Reg32 suARGB;            // 0x0fc
  Reg32 suBypass;          // 0x100
  Reg32 reservedE[3];      // 0x104
  Reg32 suRA0;             // 0x110
  Reg32 suRA1;             // 0x114
  Reg32 suRA2;             // 0x118
  Reg32 suRA3;             // 0x11c
  Reg32 suVTASlopeHi;      // 0x120
  Reg32 suVTASlopeLo;      // 0x124
  Reg32 suVTAStartHi;      // 0x128
  Reg32 suVTAStartLo;      // 0x12c
  Reg32 raControl;         // 0x130
  Reg32 raStipple;         // 0x134
  Reg32 reservedF[50];     // 0x138
  Reg32 peFogTable[20];    // 0x200
  Reg32 peFogColor;        // 0x250
  Reg32 peFogMode;         // 0x254
  Reg32 peFbzMode;         // 0x258
  Reg32 peAlphaTest;       // 0x25c
  Reg32 peAlphaMode;       // 0x260
  Reg32 peSDConst;         // 0x264
  Reg32 peFogBias;         // 0x268
  Reg32 peStencil;         // 0x26c
  Reg32 peStencilOp;       // 0x270
  Reg32 peCache;           // 0x274
  Reg32 reservedJ[4];      // 0x278
  Reg32 peColBufferAddr;   // 0x288
  Reg32 peAuxBufferAddr;   // 0x28c
  Reg32 peBufferSize;      // 0x290
  Reg32 peClipMinXMaxX;    // 0x294
  Reg32 peClipMinYMaxY;    // 0x298
  Reg32 peExMask;          // 0x29c
  Reg32 reservedK[24];     // 0x2a0
  Reg32 taControl;         // 0x300
  Sst2TmuRegs tmu;         // 0x304 .. 0x35b
  Reg32 taLfbMode;         // 0x35c
  Reg32 taLfbADConst;      // 0x360
};

static_assert(sizeof(Sst2IORegs) == 0x0e0, "Sst2IORegs size mismatch");
static_assert(sizeof(Sst2CmdFifo) == 0x024, "Sst2CmdFifo size mismatch");
static_assert(sizeof(Sst2CAMEntry) == 0x010, "Sst2CAMEntry size mismatch");
static_assert(sizeof(Sst2CRegs) == 0x578, "Sst2CRegs size mismatch");
static_assert(offsetof(Sst2CRegs, cam) == 0x400, "Sst2CRegs.cam offset mismatch");
static_assert(sizeof(Sst2TmuRegs) == 0x058, "Sst2TmuRegs size mismatch");
static_assert(sizeof(Sst2Regs) == 0x364, "Sst2Regs size mismatch");
static_assert(offsetof(Sst2Regs, suMode) == 0x070, "Sst2Regs.suMode offset mismatch");
static_assert(offsetof(Sst2Regs, peFbzMode) == 0x258, "Sst2Regs.peFbzMode offset mismatch");
static_assert(offsetof(Sst2Regs, peColBufferAddr) == 0x288, "Sst2Regs.peColBufferAddr offset mismatch");
static_assert(offsetof(Sst2Regs, taControl) == 0x300, "Sst2Regs.taControl offset mismatch");
static_assert(offsetof(Sst2Regs, tmu) == 0x304, "Sst2Regs.tmu offset mismatch");
static_assert(offsetof(Sst2Regs, taLfbMode) == 0x35c, "Sst2Regs.taLfbMode offset mismatch");

}  // namespace csim_rampage

#endif  // CSIM_RAMPAGE_SST2REGS_H
