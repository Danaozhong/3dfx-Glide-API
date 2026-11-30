/*
** hwcsysfs.c - access to a Voodoo3/4/5 through sysfs (Linux)
*/
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>

#include "hwcsysfs.h"

/* Size of the path of a file in a device directory, the directory plus "/"
 * and a file name like "resource". */
#define SYSFS_PATH_SIZE (HWC_SYSFS_DIR_SIZE + 88)
/* Size of the first line of a sysfs file. The longest one read is the first
 * line of "resource", three 64 bit hex numbers of 18 characters. */
#define SYSFS_LINE_SIZE 128

/* Expansion ROMs are at most 16MB. */
#define ROM_MAX_SIZE (16 << 20)

FxBool
hwcSysfsReadHex(const char *dir, const char *name, unsigned long long *value)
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

FxBool
hwcSysfsFindByMemBase0(FxU32 vendorID, FxU32 memBase0, char *dir, size_t dirSize)
{
  struct dirent *entry = NULL;
  DIR *devices = NULL;
  FxBool found = FXFALSE;

  devices = opendir(HWC_SYSFS_PCI_DEVICES);
  if (!devices)
    return FXFALSE;

  /* Checks the PCI devices one by one, until the one with the vendor and
   * memBase0 of the card is found. */
  while (!found && (entry = readdir(devices)) != NULL) {
    unsigned long long vendor = 0, start = 0;

    if (entry->d_name[0] == '.')
      continue;
    snprintf(dir, dirSize, "%s/%s", HWC_SYSFS_PCI_DEVICES, entry->d_name);
    /* The first line of "resource" is the start of BAR 0. */
    found = hwcSysfsReadHex(dir, "vendor", &vendor) && vendor == vendorID &&
            hwcSysfsReadHex(dir, "resource", &start) && start == memBase0;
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

FxBool
hwcSysfsReadRom(const char *dir, FxU8 **rom, FxU32 *romSize)
{
  char path[SYSFS_PATH_SIZE] = { 0 };
  FxU8 *image = NULL;
  size_t size = 0, n = 0;
  FILE *f = NULL;

  snprintf(path, sizeof(path), "%s/rom", dir);
  if (!writeSysfs(path, "1"))
    return FXFALSE;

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
    free(image);
    return FXFALSE;
  }
  *rom = image;
  *romSize = (FxU32)size;
  return FXTRUE;
}

hwcBootResult
hwcSysfsBoot(const char *dir, SstIORegs *io, FxBool isNapalm)
{
  FxU8 *rom = NULL;
  FxU32 romSize = 0;
  hwcBootResult result = HWC_BOOT_NO_ROM;

  if (!hwcSysfsReadRom(dir, &rom, &romSize))
    return HWC_BOOT_NO_ROM;
  result = hwcBootFromRom(io, rom, romSize, isNapalm);
  free(rom);
  return result;
}
