#include <stdio.h>
#include <stdlib.h>
#include <minihwc.h>
#include <hwcio.h>

#include "hwcboot.h"

FxBool hwcBootFromBios(hwcBoardInfo* bInfo) {
    if (hwcGetenv("FX_GLIDE_NO_BIOS_BOOT") && atoi(hwcGetenv("FX_GLIDE_NO_BIOS_BOOT"))) {
        // Skip UEFI BIOS boot.
        return FXTRUE;
    }

    char* biosRomFilePath = hwcGetenv("FX_GLIDE_BIOS_ROM");
    if (biosRomFilePath == NULL) {
        // No BIOS ROM file specified, fall back to a default configuration table.
        // TODO
        GDBG_INFO(80, "hwcBootFromBios: No BIOS ROM file specified using `FX_GLIDE_BIOS_ROM` envvar, skipping BIOS initialization.\n");
        return FXTRUE;
    }
    FILE* biosRomFile = fopen(biosRomFilePath, "rb");
    if (biosRomFile == NULL) {
        GDBG_INFO(80, "hwcBootFromBios: Failed to open BIOS ROM file %s\n", biosRomFilePath);
        return FXFALSE;
    }
    // Read the ROM file into a buffer.
    FxU8 rom[65536];
    size_t romSize = fread(rom, 1, sizeof(rom), biosRomFile);
    fclose(biosRomFile);
    if (romSize == 0) {
        GDBG_INFO(80, "hwcBootFromBios: BIOS ROM file is empty %s\n", biosRomFilePath);
        return FXFALSE;
    }

    hwcBootResult bootResult = hwcBootFromRom((SstIORegs *)bInfo->regInfo.ioMemBase, rom, (FxU32)romSize,
               IS_NAPALM(bInfo->pciInfo.deviceID));

    if (bootResult == HWC_BOOT_NOT_NEEDED) {
        // card is already booted by its BIOS, skip the BIOS initialization.
        GDBG_INFO(0, "hwcBootFromBios: card is already booted by its BIOS, skipping BIOS initialization.\n");
        return FXTRUE;
    } else if (bootResult == HWC_BOOT_NO_TABLE) {
        // BIOS ROM file is not found, skip the BIOS initialization.
        GDBG_INFO(80, "hwcBootFromBios: No usable configuration table in the BIOS ROM file %s\n", biosRomFilePath);
        return FXFALSE;
    }

    GDBG_INFO(0, "hwcBootFromBios: booted the card with the configuration table of its BIOS\n");
    FxU32 dramInit1 = 0;
    HWC_IO_LOAD(bInfo->regInfo, dramInit1, dramInit1);
    bInfo->sdRAM = ((dramInit1 & SST_MCTL_TYPE_SDRAM) != 0x00UL) || hwcGetenv("SSTH3_SDRAM") != NULL;
             
    return FXTRUE;


}