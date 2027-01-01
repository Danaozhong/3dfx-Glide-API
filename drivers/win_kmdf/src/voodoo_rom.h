/**
 * @file voodoo_rom.h
 * @brief PCI Expansion ROM reading and cold-boot initialization for Voodoo cards.
 */
#ifndef VOODOO_ROM_H
#define VOODOO_ROM_H

#include "voodoo_device.h"

/**
 * Reads and parses the card's PCI Expansion ROM (offset 0x30) during
 * PrepareHardware, logs the BIOS configuration & VPD, and caches the parsed
 * hwcBiosCfg in deviceContext so EvtDeviceD0Entry can boot the card on every
 * power-on (initial boot, Fast Startup / S4 resume, sleep/hibernate wake).
 */
VOID VoodooLoadRomConfig(_In_ VOODOO_DEVICE_CONTEXT *deviceContext,
                         _In_ const PCI_COMMON_CONFIG *pciConfig);

/**
 * Called from EvtDeviceD0Entry on every transition to D0. Ensures PCI I/O and
 * Memory Space decoding are enabled and cold-boots the card from the cached
 * BIOS ROM configuration if it has not been POSTed (or lost power in S3/S4).
 */
VOID VoodooEnsureCardBooted(_In_ VOODOO_DEVICE_CONTEXT *deviceContext);

#endif /* VOODOO_ROM_H */
