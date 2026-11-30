/*
** lin_boot.c - boots a Voodoo3/4/5 whose video BIOS did not run (Linux)
**
** Without a BIOS POST, e.g. on a secondary card, with UEFI without CSM or on
** non-x86 machines, the memory controller and clocks of the card are not set
** up. The register values are taken from the OEM configuration table of the
** BIOS (hwcbios.c), the ROM is read through sysfs.
*/
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>

#include <minihwc.h>
#include <hwcio.h>
#include "hwcbios.h"

#define SYSFS_PCI_DEVICES "/sys/bus/pci/devices"

/* Bits of tmuGbeInit the BIOS keeps, memory type straps of DDR boards */
#define TMUGBEINIT_KEEP_BITS 0x0e000000

static FxBool
readSysfsHex(const char *dir, const char *name, unsigned long long *value)
{
  char path[600], line[128];
  FILE *f;
  FxBool ok;

  snprintf(path, sizeof(path), "%s/%s", dir, name);
  f = fopen(path, "r");
  if (!f)
    return FXFALSE;
  ok = fgets(line, sizeof(line), f) != NULL;
  fclose(f);
  if (ok)
    *value = strtoull(line, NULL, 16);
  return ok;
}

/* The sysfs directory of the board, found by its memBase0 address. */
static FxBool
findSysfsDevice(hwcBoardInfo *bInfo, char *dir, size_t dirSize)
{
  FxU32 memBase0 = bInfo->pciInfo.pciBaseAddr[0] & ~0xfUL;
  struct dirent *entry;
  DIR *devices;
  FxBool found = FXFALSE;

  devices = opendir(SYSFS_PCI_DEVICES);
  if (!devices)
    return FXFALSE;

  while (!found && (entry = readdir(devices)) != NULL) {
    unsigned long long vendor, start;

    if (entry->d_name[0] == '.')
      continue;
    snprintf(dir, dirSize, "%s/%s", SYSFS_PCI_DEVICES, entry->d_name);
    /* The first line of "resource" is the start of BAR 0. */
    found = readSysfsHex(dir, "vendor", &vendor) && vendor == bInfo->pciInfo.vendorID &&
            readSysfsHex(dir, "resource", &start) && start == memBase0;
  }
  closedir(devices);
  return found;
}

static FxBool
writeSysfs(const char *path, const char *value)
{
  FILE *f = fopen(path, "w");
  FxBool ok;

  if (!f)
    return FXFALSE;
  ok = fputs(value, f) >= 0;
  return (fclose(f) == 0) && ok;
}

/* Reads the expansion ROM of the board, the caller frees *rom. */
static FxBool
readRom(hwcBoardInfo *bInfo, FxU8 **rom, FxU32 *romSize)
{
  char dir[512], path[600];
  FxU8 *image = NULL;
  size_t size = 0, n;
  FILE *f;

  if (!findSysfsDevice(bInfo, dir, sizeof(dir))) {
    GDBG_INFO(80, "hwcBootFromBios: board not found in " SYSFS_PCI_DEVICES "\n");
    return FXFALSE;
  }

  snprintf(path, sizeof(path), "%s/rom", dir);
  /* The ROM has to be enabled for reading. */
  if (!writeSysfs(path, "1")) {
    GDBG_INFO(80, "hwcBootFromBios: can not enable %s\n", path);
    return FXFALSE;
  }

  f = fopen(path, "rb");
  if (f) {
    /* Expansion ROMs are at most 16MB. */
    const size_t maxSize = 16 << 20;
    image = malloc(maxSize);
    if (image)
      while (size < maxSize && (n = fread(image + size, 1, maxSize - size, f)) > 0)
        size += n;
    fclose(f);
  }
  writeSysfs(path, "0");

  if (!image || size == 0) {
    GDBG_INFO(80, "hwcBootFromBios: can not read %s\n", path);
    free(image);
    return FXFALSE;
  }
  *rom = image;
  *romSize = (FxU32)size;
  return FXTRUE;
}

FxBool
hwcBootFromBios(hwcBoardInfo *bInfo)
{
#define FN_NAME "hwcBootFromBios"
  FxBool isNapalm = IS_NAPALM(bInfo->pciInfo.deviceID);
  hwcBiosCfg cfg;
  FxU8 *rom;
  FxU32 romSize, pllCtrl1, dramInit0, dramInit1, tmuGbeInit;
  FxBool haveCfg;

  if (hwcGetenv("FX_GLIDE_NO_BIOS_BOOT") && atoi(hwcGetenv("FX_GLIDE_NO_BIOS_BOOT")))
    return FXTRUE;

  if (!readRom(bInfo, &rom, &romSize))
    return FXFALSE;
  haveCfg = hwcBiosParseCfg(rom, romSize, isNapalm, &cfg);
  free(rom);
  if (!haveCfg) {
    GDBG_INFO(80, FN_NAME ": no usable configuration table in the ROM\n");
    return FXFALSE;
  }

  /* There is no flag telling whether the BIOS ran, but it would have
   * programmed the memory timings of the table. */
  HWC_IO_LOAD(bInfo->regInfo, dramInit0, dramInit0);
  if (dramInit0 == cfg.dramInit0) {
    GDBG_INFO(80, FN_NAME ": the card was booted by its BIOS\n");
    return FXTRUE;
  }

  GDBG_INFO(0, FN_NAME ": booting the card with the configuration table of its BIOS\n");

  HWC_IO_STORE(bInfo->regInfo, pciInit0, cfg.pciInit0);
  HWC_IO_STORE(bInfo->regInfo, agpInit, cfg.agpInit0);

  HWC_IO_STORE(bInfo->regInfo, pllCtrl1, cfg.pllCtrl1);
  if (cfg.pllCtrl2)
    HWC_IO_STORE(bInfo->regInfo, pllCtrl2, cfg.pllCtrl2);
  /* Flush the posted writes, and let the PLLs lock. */
  HWC_IO_LOAD(bInfo->regInfo, pllCtrl1, pllCtrl1);
  usleep(100);

  HWC_IO_STORE(bInfo->regInfo, miscInit1, cfg.miscInit1);
  HWC_IO_STORE(bInfo->regInfo, dramInit0, cfg.dramInit0);
  HWC_IO_STORE(bInfo->regInfo, dramInit1, cfg.dramInit1);
  if (cfg.hasTmuGbeInit) {
    HWC_IO_LOAD(bInfo->regInfo, tmuGbeInit, tmuGbeInit);
    tmuGbeInit = (cfg.tmuGbeInit & ~TMUGBEINIT_KEEP_BITS) | (tmuGbeInit & TMUGBEINIT_KEEP_BITS);
    HWC_IO_STORE(bInfo->regInfo, tmuGbeInit, tmuGbeInit);
  }

  /* Load the mode register of the SGRAM/SDRAM. */
  HWC_IO_STORE(bInfo->regInfo, dramData, cfg.sgramMode);
  HWC_IO_STORE(bInfo->regInfo, dramCommand, 0x10d);

  HWC_IO_STORE(bInfo->regInfo, lfbMemoryConfig, 0x1fff);
  HWC_IO_STORE(bInfo->regInfo, miscInit0, cfg.miscInit0);

  HWC_IO_LOAD(bInfo->regInfo, dramInit1, dramInit1);
  bInfo->sdRAM = ((dramInit1 & SST_MCTL_TYPE_SDRAM) != 0x00UL) || hwcGetenv("SSTH3_SDRAM") != NULL;

  return FXTRUE;
#undef FN_NAME
}
