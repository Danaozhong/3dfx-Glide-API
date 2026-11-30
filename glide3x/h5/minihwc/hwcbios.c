/*
** hwcbios.c - the OEM configuration table of the Voodoo3/4/5 video BIOS
*/
#include "hwcbios.h"

static FxU32
readLe16(const FxU8 *p)
{
  return p[0] | (p[1] << 8);
}

static FxU32
readLe32(const FxU8 *p)
{
  return p[0] | (p[1] << 8) | (p[2] << 16) | ((FxU32)p[3] << 24);
}

/* Reference clock of the PLLs, the 14.31818 MHz crystal of the board, in kHz */
#define HWC_BIOS_PLL_REF_KHZ 14318

FxU32
hwcBiosPllToKHz(FxU32 pll)
{
  FxU32 n = (pll >> 8) & 0xff;
  FxU32 m = (pll >> 2) & 0x3f;
  FxU32 k = pll & 0x3;

  /* The PLL multiplies the reference clock by (n + 2), divides it by (m + 2),
   * and then by 2^k: f = fref * (n + 2) / ((m + 2) * 2^k). */
  return ((HWC_BIOS_PLL_REF_KHZ * (n + 2)) / (m + 2)) >> k;
}

FxBool
hwcBiosParseCfg(const FxU8 *rom, FxU32 romSize, FxBool isNapalm,
                hwcBiosCfg *cfg)
{
  FxU32 romCfg, oemCfg, khz;
  FxU32 cfgSize = isNapalm ? HWC_BIOS_CFG_TMUGBEINIT + 4 : HWC_BIOS_CFG_SGRAMMODE + 4;

  /* Every PCI expansion ROM image starts with the signature bytes 0x55 0xAA.
   * Without them, this is not a ROM image, e.g. an empty flash. */
  if (romSize < HWC_BIOS_CFG_PTR_OFFSET + 2 ||
      rom[0] != HWC_BIOS_ROM_SIGNATURE0 || rom[1] != HWC_BIOS_ROM_SIGNATURE1)
    return FXFALSE;

  /* The pointers are offsets into the image. 0xffff is an erased flash
   * word, so there is no table. A pointer past the end of the image is from a
   * different BIOS layout, and following it would read beyond the buffer. */
  romCfg = readLe16(rom + HWC_BIOS_CFG_PTR_OFFSET);
  if (romCfg == HWC_BIOS_NO_PTR || romCfg + 2 > romSize)
    return FXFALSE;

  /* Same for the pointer to the OEM table, and the whole table has to be in
   * the image. */
  oemCfg = readLe16(rom + romCfg);
  if (oemCfg == HWC_BIOS_NO_PTR || oemCfg + cfgSize > romSize)
    return FXFALSE;

  rom += oemCfg;
  cfg->pciInit0  = readLe32(rom + HWC_BIOS_CFG_PCIINIT0);
  cfg->miscInit0 = readLe32(rom + HWC_BIOS_CFG_MISCINIT0);
  cfg->miscInit1 = readLe32(rom + HWC_BIOS_CFG_MISCINIT1);
  cfg->dramInit0 = readLe32(rom + HWC_BIOS_CFG_DRAMINIT0);
  cfg->dramInit1 = readLe32(rom + HWC_BIOS_CFG_DRAMINIT1);
  cfg->agpInit0  = readLe32(rom + HWC_BIOS_CFG_AGPINIT0);
  cfg->pllCtrl1  = readLe32(rom + HWC_BIOS_CFG_PLLCTRL1);
  cfg->pllCtrl2  = readLe32(rom + HWC_BIOS_CFG_PLLCTRL2);
  cfg->sgramMode = readLe32(rom + HWC_BIOS_CFG_SGRAMMODE);
  cfg->hasTmuGbeInit = isNapalm;
  cfg->tmuGbeInit = isNapalm ? readLe32(rom + HWC_BIOS_CFG_TMUGBEINIT) : 0;

  /* A wrong clock from a garbage table could damage the card. */
  khz = hwcBiosPllToKHz(cfg->pllCtrl1);
  if (khz < HWC_BIOS_MIN_MEM_CLOCK || khz > HWC_BIOS_MAX_MEM_CLOCK)
    return FXFALSE;
  if (cfg->pllCtrl2 && hwcBiosPllToKHz(cfg->pllCtrl2) > HWC_BIOS_MAX_MEM_CLOCK)
    return FXFALSE;
  if (cfg->dramInit0 == 0)
    return FXFALSE;

  return FXTRUE;
}
