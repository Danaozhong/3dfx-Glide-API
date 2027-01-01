/**
 * @file voodoo_rom.h
 * @brief PCI Expansion ROM reading and cold-boot initialization for Voodoo cards.
 */
#ifndef VOODOO_ROM_H
#define VOODOO_ROM_H

#include "voodoo_device.h"

/**
 * On UEFI systems where the video BIOS did not POST the card, reads the card's
 * PCI Expansion ROM (offset 0x30), logs the parsed BIOS configuration & VPD,
 * and boots the card via hwcBootWithCfg() if needed.
 */
VOID VoodooBootFromRom(_In_ VOODOO_DEVICE_CONTEXT *deviceContext,
                       _In_ const PCI_COMMON_CONFIG *pciConfig);

/**
 * Logs PCI command, VGA wakeup (BAR2+0xC3), and key SstIORegs to KdPrintEx.
 */
VOID VoodooDumpIoRegs(_In_ const VOODOO_DEVICE_CONTEXT *deviceContext,
                      _In_ const char *tag);

#endif /* VOODOO_ROM_H */
