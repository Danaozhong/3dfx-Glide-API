/*
** hwcboot.c - boots a Voodoo3/4/5 whose video BIOS did not run
*/

#include <h3defs.h>

#include "hwcboot.h"

#ifdef _KERNEL_MODE
#include <ntddk.h>
static void sleepUs(unsigned int us) {
  KeStallExecutionProcessor(us);
}
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void sleepUs(unsigned int us) {
  Sleep((us + 999) / 1000);
}
#else
#include <unistd.h>
static void sleepUs(unsigned int us) {
  usleep(us);
}
#endif

/* Bits of tmuGbeInit the BIOS keeps, memory type straps of DDR boards */
#define TMUGBEINIT_KEEP_BITS 0x0e000000

/* Bits of dramInit0/1 strapped by the board at reset: the number, size and
 * banks of the memory chips, and SGRAM or SDRAM. The tables of the BIOS only
 * have the timings, so these must not be overwritten.
 *
 * Ref: 3dfx Napalm (VSA-100) Datasheet Rev. 1.12, Section 4, Table 4.1
 * (Configuration Strapping: strapInfo0, pp. 50-51):
 *   - dramInit0[26]    (SST_SGRAM_NUM_CHIPSETS) <- strapInfo0[5]  (VMI_HD5)
 *   - dramInit0[29:27] (SST_H5_SGRAM_TYPE)      <- strapInfo0[15,14,6] (TV_DATA3, TV_DATA2, VMI_HD6)
 *   - dramInit0[30]    (SST_MCTL_DRAM_NUMBANKS) <- strapInfo0[16] (TV_DATA4)
 *   - dramInit1[30]    (SST_MCTL_TYPE_SDRAM)    <- strapInfo0[10] (VMI_HA2) */
#define DRAMINIT0_STRAP_BITS \
  (SST_SGRAM_NUM_CHIPSETS | SST_H5_SGRAM_TYPE | SST_MCTL_DRAM_NUMBANKS)
#define DRAMINIT1_STRAP_BITS SST_MCTL_TYPE_SDRAM

/* PCI straps of miscInit1: fast device, BIOS size, 66 MHz, AGP and device
 * type.
 *
 * Ref: 3dfx Napalm (VSA-100) Datasheet Rev. 1.12, Section 4, Table 4.1
 * (Configuration Strapping: strapInfo0, p. 51):
 *   - miscInit1[24] (SST_PCI_FAST_DEVICE) <- strapInfo0[0] (VMI_HD0, PCI DEVSEL)
 *   - miscInit1[25] (SST_PCI_BIOS_SIZE)   <- strapInfo0[1] (VMI_HD1, 32K/64K)
 *   - miscInit1[26] (SST_PCI_66_MHZ)      <- strapInfo0[2] (VMI_HD2, 33/66 MHz)
 *   - miscInit1[27] (SST_PCI_AGP_ENABLED) <- strapInfo0[3] (VMI_HD3, AGP Enable)
 *   - miscInit1[28] (SST_PCI_DEVICE_TYPE) <- strapInfo0[4] (VMI_HD4, VGA / Other multimedia) */
#define MISCINIT1_STRAP_BITS                                       \
  (SST_PCI_FAST_DEVICE | SST_PCI_BIOS_SIZE | SST_PCI_66_MHZ |      \
   SST_PCI_AGP_ENABLED | SST_PCI_DEVICE_TYPE)

/* Memory controller commands that load dramData into the mode register of
 * the SGRAM/SDRAM, and into the write mask and color registers of SGRAM */
#define DRAM_CMD_LOAD_MODE 0x10d
#define DRAM_CMD_LOAD_MASK 0x10e
#define DRAM_CMD_LOAD_COLOR 0x10f

/* Resets of miscInit0, pulsed once the clocks and the memory are set up */
#define MISCINIT0_RESET_BITS                                               \
  (SST_GRX_RESET | SST_FBI_FIFO_RESET | SST_VIDEO_RESET | SST_2D_RESET |    \
   SST_MEMORY_TIMING_RESET | SST_VGA_TIMING_RESET)

/* Clears the CLUT invert address */
#define MISCINIT1_CLUT_INVERT BIT(0)

/* vgaInit0 with the extensions of the chip enabled and the legacy VGA decode
 * disabled. Without the extensions, the chip is a plain VGA, whose writes to
 * the frame buffer are masked off after reset. */
#define VGAINIT0_BOOT                                                      \
  (SST_VGA0_EXTENSIONS | (SST_WAKEUP_3C3 << SST_VGA0_WAKEUP_SELECT_SHIFT) | \
   (SST_VGA0_DISABLE_DECODE << SST_VGA0_LEGACY_DECODE_SHIFT) |             \
   (SST_ENABLE_ALT_READBACK << SST_VGA0_CONFIG_READBACK_SHIFT))

/* lfbMemoryConfig of the BIOS at boot */
#define LFB_MEMORY_CONFIG_BOOT 0x1fff

/* Time for the PLLs to lock, in microseconds */
#define PLL_LOCK_TIME 100

FxBool
hwcBootNeeded(SstIORegs *io, const hwcBiosCfg *cfg)
{
  return (io->dramInit0 & ~DRAMINIT0_STRAP_BITS) !=
         (cfg->dramInit0 & ~DRAMINIT0_STRAP_BITS);
}

void
hwcBootWithCfg(SstIORegs *io, const hwcBiosCfg *cfg)
{
  io->pciInit0 = cfg->pciInit0;
  io->agpInit = cfg->agpInit0;

  io->pllCtrl1 = cfg->pllCtrl1;
  if (cfg->pllCtrl2)
    io->pllCtrl2 = cfg->pllCtrl2;
  /* Flush the posted writes, and let the PLLs lock. */
  (void)io->pllCtrl1;
  sleepUs(PLL_LOCK_TIME);

  io->miscInit1 = (cfg->miscInit1 & ~MISCINIT1_STRAP_BITS) |
                  (io->miscInit1 & MISCINIT1_STRAP_BITS);
  io->dramInit0 = (cfg->dramInit0 & ~DRAMINIT0_STRAP_BITS) |
                  (io->dramInit0 & DRAMINIT0_STRAP_BITS);
  io->dramInit1 = (cfg->dramInit1 & ~DRAMINIT1_STRAP_BITS) |
                  (io->dramInit1 & DRAMINIT1_STRAP_BITS);
  if (cfg->hasTmuGbeInit)
    io->tmuGbeInit = (cfg->tmuGbeInit & ~TMUGBEINIT_KEEP_BITS) |
                     (io->tmuGbeInit & TMUGBEINIT_KEEP_BITS);

  io->dramData = cfg->sgramMode;
  io->dramCommand = DRAM_CMD_LOAD_MODE;
  if (io->dramInit1 & SST_MCTL_TYPE_SDRAM) {
    io->miscInit1 = io->miscInit1 | SST_DISABLE_2D_BLOCK_WRITE;
  } else {
    io->dramData = 0xffffffff;
    io->dramCommand = DRAM_CMD_LOAD_MASK;
    io->dramData = 0;
    io->dramCommand = DRAM_CMD_LOAD_COLOR;
  }

  io->miscInit1 = io->miscInit1 | SST_CMDSTREAM_RESET;
  io->miscInit0 = cfg->miscInit0 | MISCINIT0_RESET_BITS;
  io->miscInit0 = cfg->miscInit0 & ~MISCINIT0_RESET_BITS;
  io->miscInit1 = io->miscInit1 & ~SST_CMDSTREAM_RESET;

  io->vgaInit0 = VGAINIT0_BOOT;
  io->vgaInit1 = 0;
  io->miscInit1 = io->miscInit1 | MISCINIT1_CLUT_INVERT;

  io->lfbMemoryConfig = LFB_MEMORY_CONFIG_BOOT;
}

hwcBootResult
hwcBootFromRom(SstIORegs *io, const FxU8 *rom, FxU32 romSize, FxBool isNapalm)
{
  hwcBiosCfg cfg = { 0 };

  if (!hwcBiosParseCfg(rom, romSize, isNapalm, &cfg))
    return HWC_BOOT_NO_TABLE;
  if (!hwcBootNeeded(io, &cfg))
    return HWC_BOOT_NOT_NEEDED;
  hwcBootWithCfg(io, &cfg);
  return HWC_BOOT_DONE;
}
