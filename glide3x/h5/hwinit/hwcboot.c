/*
** hwcboot.c - boots a Voodoo3/4/5 whose video BIOS did not run
*/
#include <unistd.h>

#include <h3defs.h>

#include "hwcboot.h"

/* Bits of tmuGbeInit the BIOS keeps, memory type straps of DDR boards */
#define TMUGBEINIT_KEEP_BITS 0x0e000000

/* Bits of dramInit0/1 strapped by the board at reset: the number, size and
 * banks of the memory chips, and SGRAM or SDRAM. The tables of the BIOS only
 * have the timings, so these must not be overwritten. */
#define DRAMINIT0_STRAP_BITS \
  (SST_SGRAM_NUM_CHIPSETS | SST_H5_SGRAM_TYPE | SST_MCTL_DRAM_NUMBANKS)
#define DRAMINIT1_STRAP_BITS SST_MCTL_TYPE_SDRAM

/* Memory controller command that loads dramData into the mode register of
 * the SGRAM/SDRAM */
#define DRAM_CMD_LOAD_MODE 0x10d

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
  usleep(PLL_LOCK_TIME);

  io->miscInit1 = cfg->miscInit1;
  io->dramInit0 = (cfg->dramInit0 & ~DRAMINIT0_STRAP_BITS) |
                  (io->dramInit0 & DRAMINIT0_STRAP_BITS);
  io->dramInit1 = (cfg->dramInit1 & ~DRAMINIT1_STRAP_BITS) |
                  (io->dramInit1 & DRAMINIT1_STRAP_BITS);
  if (cfg->hasTmuGbeInit)
    io->tmuGbeInit = (cfg->tmuGbeInit & ~TMUGBEINIT_KEEP_BITS) |
                     (io->tmuGbeInit & TMUGBEINIT_KEEP_BITS);

  io->dramData = cfg->sgramMode;
  io->dramCommand = DRAM_CMD_LOAD_MODE;

  io->lfbMemoryConfig = LFB_MEMORY_CONFIG_BOOT;
  io->miscInit0 = cfg->miscInit0;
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
