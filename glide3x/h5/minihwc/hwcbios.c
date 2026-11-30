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

FxU32
hwcBiosPllToKHz(FxU32 pll)
{
  FxU32 n = (pll >> 8) & 0xff;
  FxU32 m = (pll >> 2) & 0x3f;
  FxU32 k = pll & 0x3;

  return ((14318 * (n + 2)) / (m + 2)) >> k;
}

FxBool
hwcBiosParseCfg(const FxU8 *rom, FxU32 romSize, FxBool isNapalm,
                hwcBiosCfg *cfg)
{
  FxU32 romCfg, oemCfg, khz;
  FxU32 cfgSize = isNapalm ? HWC_BIOS_CFG_TMUGBEINIT + 4 : HWC_BIOS_CFG_SGRAMMODE + 4;

  if (romSize < HWC_BIOS_CFG_PTR_OFFSET + 2 || rom[0] != 0x55 || rom[1] != 0xaa)
    return FXFALSE;

  romCfg = readLe16(rom + HWC_BIOS_CFG_PTR_OFFSET);
  if (romCfg == 0xffff || romCfg + 2 > romSize)
    return FXFALSE;

  oemCfg = readLe16(rom + romCfg);
  if (oemCfg == 0xffff || oemCfg + cfgSize > romSize)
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
