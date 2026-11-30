#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "hwcbios.h"

namespace {

constexpr FxU32 kRomCfg = 0x100;
constexpr FxU32 kOemCfg = 0x200;

// 143 and 166 MHz memory clocks of Voodoo4/5 BIOSes
constexpr FxU32 kPll143MHz = 0x3a05;
constexpr FxU32 kPll166MHz = 0xe721;

void putLe16(std::vector<FxU8> &rom, FxU32 offset, FxU32 value)
{
    rom[offset] = value & 0xff;
    rom[offset + 1] = (value >> 8) & 0xff;
}

void putLe32(std::vector<FxU8> &rom, FxU32 offset, FxU32 value)
{
    putLe16(rom, offset, value & 0xffff);
    putLe16(rom, offset + 2, value >> 16);
}

// A ROM image with the pointers to the OEM configuration table at kOemCfg.
std::vector<FxU8> makeRom()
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

bool parse(const std::vector<FxU8> &rom, bool isNapalm, hwcBiosCfg *cfg)
{
    return hwcBiosParseCfg(rom.data(), static_cast<FxU32>(rom.size()),
                           isNapalm ? FXTRUE : FXFALSE, cfg);
}

} // namespace

TEST(BiosConfig, ConvertsPllValuesToKHz)
{
    EXPECT_EQ(hwcBiosPllToKHz(kPll143MHz), 143180u);
    EXPECT_EQ(hwcBiosPllToKHz(kPll166MHz), 166804u);
}

TEST(BiosConfig, ReadsTheVoodoo3Table)
{
    hwcBiosCfg cfg;
    ASSERT_TRUE(parse(makeRom(), false, &cfg));

    EXPECT_EQ(cfg.pciInit0, 0x01841320u);
    EXPECT_EQ(cfg.miscInit0, 0x11111111u);
    EXPECT_EQ(cfg.miscInit1, 0x22222222u);
    EXPECT_EQ(cfg.dramInit0, 0x001ea9b9u);
    EXPECT_EQ(cfg.dramInit1, 0x00240031u);
    EXPECT_EQ(cfg.agpInit0, 0x33333333u);
    EXPECT_EQ(cfg.pllCtrl1, kPll166MHz);
    EXPECT_EQ(cfg.pllCtrl2, 0u);
    EXPECT_EQ(cfg.sgramMode, 0x37u);
    EXPECT_FALSE(cfg.hasTmuGbeInit);
}

TEST(BiosConfig, ReadsTmuGbeInitOfVoodoo45)
{
    hwcBiosCfg cfg;
    ASSERT_TRUE(parse(makeRom(), true, &cfg));

    EXPECT_TRUE(cfg.hasTmuGbeInit);
    EXPECT_EQ(cfg.tmuGbeInit, 0x000a0f00u);
}

TEST(BiosConfig, RejectsImagesWithoutRomSignature)
{
    auto rom = makeRom();
    rom[1] = 0x00;
    hwcBiosCfg cfg;
    EXPECT_FALSE(parse(rom, false, &cfg));
}

TEST(BiosConfig, RejectsMissingTables)
{
    hwcBiosCfg cfg;

    auto noRomCfg = makeRom();
    putLe16(noRomCfg, HWC_BIOS_CFG_PTR_OFFSET, 0xffff);
    EXPECT_FALSE(parse(noRomCfg, false, &cfg));

    auto noOemCfg = makeRom();
    putLe16(noOemCfg, kRomCfg, 0xffff);
    EXPECT_FALSE(parse(noOemCfg, false, &cfg));
}

TEST(BiosConfig, RejectsTablesBeyondTheImage)
{
    auto rom = makeRom();
    hwcBiosCfg cfg;

    // The Voodoo3 table fits, the longer Voodoo4/5 table does not.
    const FxU32 v3End = kOemCfg + HWC_BIOS_CFG_SGRAMMODE + 4;
    rom.resize(v3End);
    EXPECT_TRUE(parse(rom, false, &cfg));
    EXPECT_FALSE(parse(rom, true, &cfg));

    rom.resize(v3End - 1);
    EXPECT_FALSE(parse(rom, false, &cfg));

    rom.resize(HWC_BIOS_CFG_PTR_OFFSET + 1);
    EXPECT_FALSE(parse(rom, false, &cfg));
}

TEST(BiosConfig, RejectsImplausibleClocks)
{
    hwcBiosCfg cfg;

    auto noClock = makeRom();
    putLe32(noClock, kOemCfg + HWC_BIOS_CFG_PLLCTRL1, 0xffffffff);
    EXPECT_FALSE(parse(noClock, false, &cfg));

    // n = 0x30, m = 1, k = 3: 85 MHz / 8
    auto slowClock = makeRom();
    putLe32(slowClock, kOemCfg + HWC_BIOS_CFG_PLLCTRL1, 0x3007);
    EXPECT_FALSE(parse(slowClock, false, &cfg));

    // n = 0x50, m = 1, k = 0: 391 MHz
    auto fastClock = makeRom();
    putLe32(fastClock, kOemCfg + HWC_BIOS_CFG_PLLCTRL1, 0x5004);
    EXPECT_FALSE(parse(fastClock, false, &cfg));

    // n = 0x2c, m = 1, k = 0: 219 MHz
    auto overclocked = makeRom();
    putLe32(overclocked, kOemCfg + HWC_BIOS_CFG_PLLCTRL1, 0x2c04);
    EXPECT_FALSE(parse(overclocked, false, &cfg));

    auto fastSecondClock = makeRom();
    putLe32(fastSecondClock, kOemCfg + HWC_BIOS_CFG_PLLCTRL2, 0x5004);
    EXPECT_FALSE(parse(fastSecondClock, false, &cfg));
}

TEST(BiosConfig, RejectsTablesWithoutMemoryTimings)
{
    auto rom = makeRom();
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_DRAMINIT0, 0);
    hwcBiosCfg cfg;
    EXPECT_FALSE(parse(rom, false, &cfg));
}
