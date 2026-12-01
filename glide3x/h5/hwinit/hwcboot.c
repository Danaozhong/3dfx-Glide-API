/*
** hwcboot.c - boots a Voodoo3/4/5 whose video BIOS did not run
*/
#include <unistd.h>

#include "hwcboot.h"

/* Bits of tmuGbeInit the BIOS keeps, memory type straps of DDR boards */
#define TMUGBEINIT_KEEP_BITS 0x0e000000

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
  return io->dramInit0 != cfg->dramInit0;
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
  io->dramInit0 = cfg->dramInit0;
  io->dramInit1 = cfg->dramInit1;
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
