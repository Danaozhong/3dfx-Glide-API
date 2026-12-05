/*
** hwcmap.h - sizes of the memory ranges of a Voodoo Banshee/3/4/5 that are
** mapped into the address space
**
** Header only, so that the unit tests can check them without minihwc.
*/
#ifndef HWCMAP_H
#define HWCMAP_H

#include <3dfx.h>

/* Size of the two memory ranges (BAR 0 and 1) of every chip: the tiled LFB of
 * a 16 MB card ends beyond 16 MB, and the 3D LFB begins at SST_LFB_OFFSET. */
#define HWC_MEM_RANGE_SIZE 0x2000000UL

/* Size of the range of BAR 2 on a Voodoo3 and older, and of the ROM */
#define HWC_SMALL_RANGE_SIZE 0x1000000UL

/**
 * @brief The size to map of a PCI base address of the card.
 *
 * @param[in] bar The base address register: 0 the registers, 1 the frame
 * buffer, 2 the I/O ports, 3 the ROM.
 * @param[in] isNapalm FXTRUE for a Voodoo4/5.
 * @return The size in bytes, 0 for an unknown register.
 */
static FxU32
hwcMapRangeSize(FxU32 bar, FxBool isNapalm)
{
  switch (bar) {
  case 0:
  case 1:
    return HWC_MEM_RANGE_SIZE;
  case 2:
    return isNapalm ? HWC_MEM_RANGE_SIZE : HWC_SMALL_RANGE_SIZE;
  case 3:
    return HWC_SMALL_RANGE_SIZE;
  default:
    return 0;
  }
}

#endif /* HWCMAP_H */
