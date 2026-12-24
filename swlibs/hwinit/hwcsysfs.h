/*
** hwcsysfs.h - access to a Voodoo3/4/5 through sysfs (Linux)
*/
#ifndef HWCSYSFS_H
#define HWCSYSFS_H

#include <stddef.h>

#include "hwcboot.h"

#define HWC_SYSFS_PCI_DEVICES "/sys/bus/pci/devices"

/* Size of the path of a device directory, e.g.
 * "/sys/bus/pci/devices/0000:01:00.0" has 34 characters. */
#define HWC_SYSFS_DIR_SIZE 512

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Reads the first line of a sysfs file as a hex number.
 * @param[in] dir The device directory.
 * @param[in] name The file in @p dir.
 * @param[out] value The number, unchanged on failure.
 * @return FXFALSE if the file can not be read.
 */
FxBool hwcSysfsReadHex(const char *dir, const char *name, unsigned long long *value);

/**
 * @brief Finds the sysfs directory of a card by its memBase0 address.
 *
 * Glide finds the card through its own PCI scan, which does not give the
 * sysfs name of the device.
 *
 * @param[in] vendorID The PCI vendor of the card.
 * @param[in] memBase0 The address of BAR 0.
 * @param[out] dir The device directory, e.g. /sys/bus/pci/devices/0000:01:00.0.
 * @param[in] dirSize Size of @p dir.
 * @return FXFALSE if no device matches.
 */
FxBool hwcSysfsFindByMemBase0(FxU32 vendorID, FxU32 memBase0, char *dir,
                              size_t dirSize);

/**
 * @brief Reads the expansion ROM of a card.
 *
 * The ROM is read from the "rom" file in sysfs, which has to be enabled for
 * reading by writing "1" to it, and is disabled again afterwards.
 *
 * @param[in] dir The device directory.
 * @param[out] rom The ROM image, the caller frees it.
 * @param[out] romSize Size of @p rom in bytes.
 * @return FXFALSE if the ROM can not be read, e.g. without root rights.
 */
FxBool hwcSysfsReadRom(const char *dir, FxU8 **rom, FxU32 *romSize);

/**
 * @brief Boots a card with the configuration table in its ROM, if needed.
 * @param[in] dir The device directory.
 * @param[in] io The memory mapped I/O registers of the card.
 * @param[in] isNapalm FXTRUE for a Voodoo4/5.
 * @return What was done, see hwcBootResult.
 */
hwcBootResult hwcSysfsBoot(const char *dir, SstIORegs *io, FxBool isNapalm);

#ifdef __cplusplus
}
#endif

#endif /* HWCSYSFS_H */
