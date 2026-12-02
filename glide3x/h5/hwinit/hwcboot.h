/*
** hwcboot.h - boots a Voodoo3/4/5 whose video BIOS did not run
**
** Without a BIOS POST, e.g. on a secondary card, with UEFI without CSM or on
** non-x86 machines, the clocks and the memory controller of the card are not
** set up. This programs them with the values of the OEM configuration table
** of the BIOS (hwcbios.h), like the BIOS does.
*/
#ifndef HWCBOOT_H
#define HWCBOOT_H

#include <3dfx.h>
#include <h3regs.h>

#include "hwcbios.h"

typedef enum {
  HWC_BOOT_DONE,        /* the card was booted */
  HWC_BOOT_NOT_NEEDED,  /* the BIOS already booted the card */
  HWC_BOOT_NO_ROM,      /* the ROM can not be read */
  HWC_BOOT_NO_TABLE     /* the ROM has no usable configuration table */
} hwcBootResult;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Whether the card still has to be booted.
 *
 * There is no flag telling whether the BIOS ran, but it would have
 * programmed the memory timings of the table. The memory size and type bits
 * of dramInit0 are strapped by the board and not in the table, so they are
 * not compared.
 *
 * @param[in] io The memory mapped I/O registers of the card.
 * @param[in] cfg The configuration table of its BIOS.
 * @return FXTRUE if the memory timings differ from the table.
 */
FxBool hwcBootNeeded(SstIORegs *io, const hwcBiosCfg *cfg);

/**
 * @brief Boots the card with the configuration table of its BIOS.
 *
 * Programs the registers in the order of the BIOS POST: PCI and AGP, the
 * PLLs, the memory controller, the mode register of the SGRAM/SDRAM and the
 * write mask and color registers of SGRAM. Then it resets the chip, enables
 * the extensions of its VGA core without the legacy VGA decode, and sets
 * lfbMemoryConfig. The strapped memory size and type bits of dramInit0 and
 * dramInit1 are kept.
 *
 * @param[in] io The memory mapped I/O registers of the card.
 * @param[in] cfg The configuration table of its BIOS.
 */
void hwcBootWithCfg(SstIORegs *io, const hwcBiosCfg *cfg);

/**
 * @brief Boots the card with the configuration table in its ROM, if needed.
 * @param[in] io The memory mapped I/O registers of the card.
 * @param[in] rom The ROM image of the card.
 * @param[in] romSize Size of @p rom in bytes.
 * @param[in] isNapalm FXTRUE for a Voodoo4/5.
 * @return HWC_BOOT_DONE, HWC_BOOT_NOT_NEEDED or HWC_BOOT_NO_TABLE.
 */
hwcBootResult hwcBootFromRom(SstIORegs *io, const FxU8 *rom, FxU32 romSize,
                             FxBool isNapalm);

#ifdef __cplusplus
}
#endif

#endif /* HWCBOOT_H */
