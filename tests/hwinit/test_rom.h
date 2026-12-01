#pragma once

#include <vector>

#include "hwcbios.h"

namespace test_rom {

constexpr FxU32 kRomCfg = 0x100;
constexpr FxU32 kOemCfg = 0x200;

// 143 and 166 MHz memory clocks of Voodoo4/5 BIOSes
constexpr FxU32 kPll143MHz = 0x3a05;
constexpr FxU32 kPll166MHz = 0xe721;

inline void putLe16(std::vector<FxU8> &rom, FxU32 offset, FxU32 value)
{
    rom[offset] = value & 0xff;
    rom[offset + 1] = (value >> 8) & 0xff;
}

inline void putLe32(std::vector<FxU8> &rom, FxU32 offset, FxU32 value)
{
    putLe16(rom, offset, value & 0xffff);
    putLe16(rom, offset + 2, value >> 16);
}

// A ROM image with the pointers to the OEM configuration table at kOemCfg.
inline std::vector<FxU8> makeRom()
{
    std::vector<FxU8> rom(0x8000, 0);
    rom[0] = 0x55;
    rom[1] = 0xaa;
    putLe16(rom, HWC_BIOS_CFG_PTR_OFFSET, kRomCfg);
    putLe16(rom, kRomCfg, kOemCfg);

    putLe32(rom, kOemCfg + HWC_BIOS_CFG_PCIINIT0, 0x01841320);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_MISCINIT0, 0x11111111);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_MISCINIT1, 0x22222222);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_DRAMINIT0, 0x001ea9b9);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_DRAMINIT1, 0x00240031);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_AGPINIT0, 0x33333333);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_PLLCTRL1, kPll166MHz);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_PLLCTRL2, 0);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_SGRAMMODE, 0x37);
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_TMUGBEINIT, 0x000a0f00);
    return rom;
}

} // namespace test_rom
