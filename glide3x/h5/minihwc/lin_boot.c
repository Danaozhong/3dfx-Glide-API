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

/* Size of the path of a device directory, e.g.
 * "/sys/bus/pci/devices/0000:01:00.0" has 34 characters. */
#define SYSFS_DIR_SIZE 512
/* Size of the path of a file in a device directory, the directory plus "/"
 * and a file name like "resource". */
#define SYSFS_PATH_SIZE (SYSFS_DIR_SIZE + 88)
/* Size of the first line of a sysfs file. The longest one read is the first
 * line of "resource", three 64 bit hex numbers of 18 characters. */
#define SYSFS_LINE_SIZE 128

/* Expansion ROMs are at most 16MB. */
#define ROM_MAX_SIZE (16 << 20)

/* Bits of tmuGbeInit the BIOS keeps, memory type straps of DDR boards */
#define TMUGBEINIT_KEEP_BITS 0x0e000000

/* Memory controller command that loads dramData into the mode register of
 * the SGRAM/SDRAM */
#define DRAM_CMD_LOAD_MODE 0x10d

/* lfbMemoryConfig of the BIOS at boot */
#define LFB_MEMORY_CONFIG_BOOT 0x1fff

/**
 * @brief Reads the first line of a sysfs file as a hex number.
 * @param[in] dir The device directory.
 * @param[in] name The file in @p dir.
 * @param[out] value The number, unchanged on failure.
 * @return FXFALSE if the file can not be read.
 */
static FxBool
readSysfsHex(const char *dir, const char *name, unsigned long long *value)
{
  char path[SYSFS_PATH_SIZE] = { 0 };
  char line[SYSFS_LINE_SIZE] = { 0 };
  FILE *f = NULL;
  FxBool ok = FXFALSE;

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

/**
 * @brief Finds the sysfs directory of the board.
 *
 * Glide finds the board through its own PCI scan, which does not give the
 * sysfs name of the device, so the device is matched by the vendor and the
 * memBase0 address instead.
 *
 * @param[in] bInfo The board.
 * @param[out] dir The device directory, e.g. /sys/bus/pci/devices/0000:01:00.0.
 * @param[in] dirSize Size of @p dir.
 * @return FXFALSE if no device matches.
 */
static FxBool
findSysfsDevice(hwcBoardInfo *bInfo, char *dir, size_t dirSize)
{
  FxU32 memBase0 = bInfo->pciInfo.pciBaseAddr[0] & ~0xfUL;
  struct dirent *entry = NULL;
  DIR *devices = NULL;
  FxBool found = FXFALSE;

  devices = opendir(SYSFS_PCI_DEVICES);
  if (!devices)
    return FXFALSE;

  /* Checks the PCI devices one by one, until the one with the vendor and
   * memBase0 of the board is found. */
  while (!found && (entry = readdir(devices)) != NULL) {
    unsigned long long vendor = 0, start = 0;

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

/**
 * @brief Writes a value to a sysfs file.
 * @param[in] path The file.
 * @param[in] value The value.
 * @return FXFALSE if the file can not be written.
 */
static FxBool
writeSysfs(const char *path, const char *value)
{
  FILE *f = fopen(path, "w");
  FxBool ok = FXFALSE;

  if (!f)
    return FXFALSE;
  ok = fputs(value, f) >= 0;
  return (fclose(f) == 0) && ok;
}

/**
 * @brief Reads the expansion ROM of the board.
 *
 * The ROM is read from the "rom" file in sysfs, which has to be enabled for
 * reading by writing "1" to it, and is disabled again afterwards.
 *
 * @param[in] bInfo The board.
 * @param[out] rom The ROM image, the caller frees it.
 * @param[out] romSize Size of @p rom in bytes.
 * @return FXFALSE if the ROM can not be read, e.g. without root rights.
 */
static FxBool
readRom(hwcBoardInfo *bInfo, FxU8 **rom, FxU32 *romSize)
{
  char dir[SYSFS_DIR_SIZE] = { 0 };
  char path[SYSFS_PATH_SIZE] = { 0 };
  FxU8 *image = NULL;
  size_t size = 0, n = 0;
  FILE *f = NULL;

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
    image = malloc(ROM_MAX_SIZE);
    if (image)
      while (size < ROM_MAX_SIZE && (n = fread(image + size, 1, ROM_MAX_SIZE - size, f)) > 0)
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

/**
 * @brief Boots the board with the OEM configuration table of its BIOS.
 *
 * Programs the registers in the order of the BIOS POST: PCI and AGP, the
 * PLLs, the memory controller, the mode register of the SGRAM/SDRAM, and
 * last lfbMemoryConfig and miscInit0.
 *
 * @see minihwc.h
 */
FxBool
hwcBootFromBios(hwcBoardInfo *bInfo)
{
#define FN_NAME "hwcBootFromBios"
  FxBool isNapalm = IS_NAPALM(bInfo->pciInfo.deviceID);
  hwcBiosCfg cfg = { 0 };
  FxU8 *rom = NULL;
  FxU32 romSize = 0, pllCtrl1 = 0, dramInit0 = 0, dramInit1 = 0, tmuGbeInit = 0;
  FxBool haveCfg = FXFALSE;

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

  HWC_IO_STORE(bInfo->regInfo, dramData, cfg.sgramMode);
  HWC_IO_STORE(bInfo->regInfo, dramCommand, DRAM_CMD_LOAD_MODE);

  HWC_IO_STORE(bInfo->regInfo, lfbMemoryConfig, LFB_MEMORY_CONFIG_BOOT);
  HWC_IO_STORE(bInfo->regInfo, miscInit0, cfg.miscInit0);

  HWC_IO_LOAD(bInfo->regInfo, dramInit1, dramInit1);
  bInfo->sdRAM = ((dramInit1 & SST_MCTL_TYPE_SDRAM) != 0x00UL) || hwcGetenv("SSTH3_SDRAM") != NULL;

  return FXTRUE;
#undef FN_NAME
}
