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

static void
copyTrimmedAscii(char *dst, FxU32 dstSize, const FxU8 *src, FxU32 srcLen)
{
  FxU32 start = 0;
  FxU32 end = srcLen;
  FxU32 outLen, i;

  if (dstSize == 0)
    return;

  while (start < end && (src[start] == ' ' || src[start] == '\0'))
    start++;
  while (end > start && (src[end - 1] == ' ' || src[end - 1] == '\0'))
    end--;

  outLen = end - start;
  if (outLen >= dstSize)
    outLen = dstSize - 1;

  for (i = 0; i < outLen; i++) {
    FxU8 c = src[start + i];
    dst[i] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
  }
  dst[outLen] = '\0';
}

FxBool
hwcBiosParseVpd(const FxU8 *rom, FxU32 romSize, hwcBiosVpd *vpd)
{
  FxU32 pcir, vpdOff, idLen, pos, i;
  FxU8 *raw = (FxU8 *)vpd;

  for (i = 0; i < sizeof(*vpd); i++)
    raw[i] = 0;

  if (romSize < HWC_BIOS_PCIR_PTR_OFFSET + 2 ||
      rom[0] != HWC_BIOS_ROM_SIGNATURE0 || rom[1] != HWC_BIOS_ROM_SIGNATURE1)
    return FXFALSE;

  pcir = readLe16(rom + HWC_BIOS_PCIR_PTR_OFFSET);
  if (pcir + HWC_BIOS_PCIR_VPD_OFFSET + 2 > romSize)
    return FXFALSE;
  if (rom[pcir] != 'P' || rom[pcir + 1] != 'C' ||
      rom[pcir + 2] != 'I' || rom[pcir + 3] != 'R')
    return FXFALSE;

  vpdOff = readLe16(rom + pcir + HWC_BIOS_PCIR_VPD_OFFSET);
  if (vpdOff == 0 || vpdOff == HWC_BIOS_NO_PTR || vpdOff + 3 > romSize)
    return FXFALSE;

  /* VPD must begin with the Large Resource Identifier String tag (0x82). */
  if (rom[vpdOff] != HWC_BIOS_VPD_TAG_ID)
    return FXFALSE;

  idLen = readLe16(rom + vpdOff + 1);
  if (vpdOff + 3 + idLen > romSize)
    return FXFALSE;

  copyTrimmedAscii(vpd->id, sizeof(vpd->id), rom + vpdOff + 3, idLen);

  pos = vpdOff + 3 + idLen;
  if (pos + 3 <= romSize && rom[pos] == HWC_BIOS_VPD_TAG_RO) {
    FxU32 roLen = readLe16(rom + pos + 1);
    FxU32 cur = pos + 3;
    FxU32 end = cur + roLen;
    if (end > romSize)
      return FXFALSE;

    while (cur + 3 <= end) {
      FxU8 k0 = rom[cur];
      FxU8 k1 = rom[cur + 1];
      FxU8 len = rom[cur + 2];
      const FxU8 *val = rom + cur + 3;

      if (cur + 3 + len > end)
        break;

      if (k0 == 'P' && k1 == 'N')
        copyTrimmedAscii(vpd->partNumber, sizeof(vpd->partNumber), val, len);
      else if (k0 == 'E' && k1 == 'C')
        copyTrimmedAscii(vpd->engChange, sizeof(vpd->engChange), val, len);
      else if (k0 == 'S' && k1 == 'N')
        copyTrimmedAscii(vpd->serialNumber, sizeof(vpd->serialNumber), val, len);
      else if (k0 == 'R' && k1 == 'L')
        copyTrimmedAscii(vpd->releaseLevel, sizeof(vpd->releaseLevel), val, len);

      cur += 3 + len;
    }
  }

  return FXTRUE;
}
