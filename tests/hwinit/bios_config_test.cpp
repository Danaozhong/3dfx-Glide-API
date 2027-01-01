#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "hwcbios.h"
#include "test_rom.h"

using namespace test_rom;

namespace {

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

namespace {

std::vector<FxU8> makeRomWithVpd()
{
    auto rom = makeRom();
    rom.resize(0x200, 0);

    // PCIR header at 0x180 pointing to VPD at 0x0A0
    const FxU32 kPcir = 0x180;
    const FxU32 kVpd = 0x0A0;
    putLe16(rom, HWC_BIOS_PCIR_PTR_OFFSET, kPcir);
    rom[kPcir + 0] = 'P';
    rom[kPcir + 1] = 'C';
    rom[kPcir + 2] = 'I';
    rom[kPcir + 3] = 'R';
    putLe16(rom, kPcir + HWC_BIOS_PCIR_VPD_OFFSET, kVpd);

    // Exact 3dfx Voodoo5 VPD layout
    const FxU8 vpdBytes[] = {
        0x82, 0x08, 0x00, '3', 'D', 'f', 'x', ' ', 'V', 'P', 'D',
        0x90, 0x3D, 0x00,
        'P', 'N', 0x07, '0', '8', '4', '6', '0', '0', '1',
        'E', 'C', 0x03, 'J', '0', '0',
        'S', 'N', 0x1E, ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
        'F', '2', '6', '0', '9', '7', '1', '0', '0', '0', '0', '0', '7', 'B', 'M', 'Q', 'R', 'E',
        'R', 'L', 0x07, '1', '.', '0', '5', ' ', ' ', ' ',
        0x79
    };
    std::memcpy(rom.data() + kVpd, vpdBytes, sizeof(vpdBytes));
    return rom;
}

} // namespace

TEST(BiosVpd, Parses3dfxVpdFieldsAndTrimsSpaces)
{
    auto rom = makeRomWithVpd();
    hwcBiosVpd vpd;
    ASSERT_TRUE(hwcBiosParseVpd(rom.data(), static_cast<FxU32>(rom.size()), &vpd));

    EXPECT_STREQ(vpd.id, "3Dfx VPD");
    EXPECT_STREQ(vpd.partNumber, "0846001");
    EXPECT_STREQ(vpd.engChange, "J00");
    EXPECT_STREQ(vpd.serialNumber, "F260971000007BMQRE");
    EXPECT_STREQ(vpd.releaseLevel, "1.05");
}

TEST(BiosVpd, RejectsMissingOrInvalidPcirAndVpd)
{
    hwcBiosVpd vpd;

    // Missing PCIR signature
    auto noPcir = makeRomWithVpd();
    noPcir[0x180] = 'X';
    EXPECT_FALSE(hwcBiosParseVpd(noPcir.data(), static_cast<FxU32>(noPcir.size()), &vpd));

    // Zero VPD pointer
    auto zeroVpd = makeRomWithVpd();
    putLe16(zeroVpd, 0x180 + HWC_BIOS_PCIR_VPD_OFFSET, 0);
    EXPECT_FALSE(hwcBiosParseVpd(zeroVpd.data(), static_cast<FxU32>(zeroVpd.size()), &vpd));

    // Truncated VPD-R block
    auto truncated = makeRomWithVpd();
    truncated.resize(0x0C0);
    putLe16(truncated, HWC_BIOS_PCIR_PTR_OFFSET, 0x080);
    truncated[0x080] = 'P';
    truncated[0x081] = 'C';
    truncated[0x082] = 'I';
    truncated[0x083] = 'R';
    putLe16(truncated, 0x080 + HWC_BIOS_PCIR_VPD_OFFSET, 0x0A0);
    EXPECT_FALSE(hwcBiosParseVpd(truncated.data(), static_cast<FxU32>(truncated.size()), &vpd));
}
