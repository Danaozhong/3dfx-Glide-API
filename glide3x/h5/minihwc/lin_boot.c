/*
** lin_boot.c - boots a Voodoo3/4/5 whose video BIOS did not run (Linux)
**
** The boot itself is in the voodoo_hwinit library (glide3x/h5/hwinit), this
** finds the card in sysfs and updates the board info of minihwc.
*/
#include <stddef.h>
#include <stdlib.h>

#include <minihwc.h>
#include <hwcio.h>
#include "hwcsysfs.h"

FxBool
hwcBootFromBios(hwcBoardInfo *bInfo)
{
#define FN_NAME "hwcBootFromBios"
  char dir[HWC_SYSFS_DIR_SIZE] = { 0 };
  FxU32 memBase0 = bInfo->pciInfo.pciBaseAddr[0] & ~0xfUL;
  FxU32 dramInit1 = 0;

  if (hwcGetenv("FX_GLIDE_NO_BIOS_BOOT") && atoi(hwcGetenv("FX_GLIDE_NO_BIOS_BOOT")))
    return FXTRUE;

  if (!hwcSysfsFindByMemBase0(bInfo->pciInfo.vendorID, memBase0, dir, sizeof(dir))) {
    GDBG_INFO(80, FN_NAME ": board not found in " HWC_SYSFS_PCI_DEVICES "\n");
    return FXFALSE;
  }

  switch (hwcSysfsBoot(dir, (SstIORegs *)bInfo->regInfo.ioMemBase,
                       IS_NAPALM(bInfo->pciInfo.deviceID))) {
  case HWC_BOOT_NOT_NEEDED:
    GDBG_INFO(80, FN_NAME ": the card was booted by its BIOS\n");
    return FXTRUE;
  case HWC_BOOT_NO_ROM:
    GDBG_INFO(80, FN_NAME ": can not read %s/rom\n", dir);
    return FXFALSE;
  case HWC_BOOT_NO_TABLE:
    GDBG_INFO(80, FN_NAME ": no usable configuration table in the ROM\n");
    return FXFALSE;
  case HWC_BOOT_DONE:
  default:
    break;
  }

  GDBG_INFO(0, FN_NAME ": booted the card with the configuration table of its BIOS\n");
  HWC_IO_LOAD(bInfo->regInfo, dramInit1, dramInit1);
  bInfo->sdRAM = ((dramInit1 & SST_MCTL_TYPE_SDRAM) != 0x00UL) || hwcGetenv("SSTH3_SDRAM") != NULL;

  return FXTRUE;
#undef FN_NAME
}
