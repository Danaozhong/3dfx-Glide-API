#include <gtest/gtest.h>

#include <vector>

#include <h3defs.h>

#include "hwcboot.h"
#include "test_rom.h"

using namespace test_rom;

namespace {

// The resets of miscInit0, the bit of miscInit1 that clears the CLUT invert
// address, and vgaInit0 with the extensions and without the legacy decode
constexpr FxU32 kResetBits = 0xf3;
constexpr FxU32 kClutInvert = 0x1;
// The PCI straps of miscInit1, kept from the card
constexpr FxU32 kPciStraps = 0x1f000000;
constexpr FxU32 kVgaInit0 = 0x340;

// The I/O registers of a card that was not booted, in RAM
struct Registers {
    alignas(4) unsigned char storage[sizeof(SstIORegs)] = {};
    SstIORegs *io = reinterpret_cast<SstIORegs *>(storage);
};

hwcBootResult boot(Registers &regs, const std::vector<FxU8> &rom, bool isNapalm)
{
    return hwcBootFromRom(regs.io, rom.data(), static_cast<FxU32>(rom.size()),
                          isNapalm ? FXTRUE : FXFALSE);
}

} // namespace

TEST(Boot, ProgramsTheRegistersOfTheTable)
{
    Registers regs;

    EXPECT_EQ(boot(regs, makeRom(), false), HWC_BOOT_DONE);
    EXPECT_EQ(regs.io->pciInit0, 0x01841320u);
    EXPECT_EQ(regs.io->agpInit, 0x33333333u);
    EXPECT_EQ(regs.io->pllCtrl1, kPll166MHz);
    EXPECT_EQ(regs.io->pllCtrl2, 0u);
    EXPECT_EQ(regs.io->miscInit1, (0x22222222u & ~kPciStraps) | kClutInvert);
    EXPECT_EQ(regs.io->dramInit0, 0x001ea9b9u);
    EXPECT_EQ(regs.io->dramInit1, 0x00240031u);
    EXPECT_EQ(regs.io->lfbMemoryConfig, 0x1fffu);
    EXPECT_EQ(regs.io->miscInit0, 0x11111111u & ~kResetBits);
    EXPECT_EQ(regs.io->tmuGbeInit, 0u);
    EXPECT_EQ(regs.io->vgaInit0, kVgaInit0);
    EXPECT_EQ(regs.io->vgaInit1, 0u);
}

TEST(Boot, LoadsTheWriteMaskAndColorOfSgram)
{
    Registers regs;

    EXPECT_EQ(boot(regs, makeRom(), false), HWC_BOOT_DONE);
    // The color is loaded last, after the mode register and the mask.
    EXPECT_EQ(regs.io->dramData, 0u);
    EXPECT_EQ(regs.io->dramCommand, 0x10fu);
}

TEST(Boot, DisablesTheBlockWritesOfSdram)
{
    Registers regs;
    regs.io->dramInit1 = SST_MCTL_TYPE_SDRAM;

    EXPECT_EQ(boot(regs, makeRom(), false), HWC_BOOT_DONE);
    EXPECT_EQ(regs.io->dramData, 0x37u);
    EXPECT_EQ(regs.io->dramCommand, 0x10du);
    EXPECT_TRUE(regs.io->miscInit1 & SST_DISABLE_2D_BLOCK_WRITE);
}

TEST(Boot, ProgramsTheSecondPllIfTheTableSetsIt)
{
    Registers regs;
    auto rom = makeRom();
    putLe32(rom, kOemCfg + HWC_BIOS_CFG_PLLCTRL2, kPll143MHz);

    EXPECT_EQ(boot(regs, rom, false), HWC_BOOT_DONE);
    EXPECT_EQ(regs.io->pllCtrl2, kPll143MHz);
}

TEST(Boot, KeepsTheMemoryTypeStrapsOfTmuGbeInit)
{
    Registers regs;
    regs.io->tmuGbeInit = 0x0e000005;

    EXPECT_EQ(boot(regs, makeRom(), true), HWC_BOOT_DONE);
    EXPECT_EQ(regs.io->tmuGbeInit, 0x0e0a0f00u);
}

TEST(Boot, KeepsTheMemoryStrapsOfDramInit)
{
    Registers regs;
    // 8 chips of 16 Mbit SDRAM, the straps of a 16 MB board
    regs.io->dramInit0 = SST_SGRAM_NUM_CHIPSETS | SST_SGRAM_TYPE_16MBIT;
    regs.io->dramInit1 = SST_MCTL_TYPE_SDRAM;

    EXPECT_EQ(boot(regs, makeRom(), false), HWC_BOOT_DONE);
    EXPECT_EQ(regs.io->dramInit0, 0x001ea9b9u | SST_SGRAM_NUM_CHIPSETS | SST_SGRAM_TYPE_16MBIT);
    EXPECT_EQ(regs.io->dramInit1, 0x00240031u | SST_MCTL_TYPE_SDRAM);
}

TEST(Boot, KeepsThePciStrapsOfMiscInit1)
{
    Registers regs;
    regs.io->miscInit1 = SST_PCI_FAST_DEVICE | SST_PCI_BIOS_SIZE;

    EXPECT_EQ(boot(regs, makeRom(), false), HWC_BOOT_DONE);
    EXPECT_EQ(regs.io->miscInit1 & kPciStraps,
              static_cast<FxU32>(SST_PCI_FAST_DEVICE | SST_PCI_BIOS_SIZE));
}

TEST(Boot, LeavesACardBootedByItsBiosAlone)
{
    Registers regs;
    regs.io->dramInit0 = 0x001ea9b9;
    regs.io->pllCtrl1 = 0x1234;

    EXPECT_EQ(boot(regs, makeRom(), false), HWC_BOOT_NOT_NEEDED);
    EXPECT_EQ(regs.io->pllCtrl1, 0x1234u);
    EXPECT_EQ(regs.io->miscInit0, 0u);
}

TEST(Boot, LeavesACardBootedByItsBiosAloneWhateverItsMemoryStraps)
{
    Registers regs;
    regs.io->dramInit0 = 0x001ea9b9 | SST_SGRAM_NUM_CHIPSETS | SST_SGRAM_TYPE_16MBIT;
    regs.io->pllCtrl1 = 0x1234;

    EXPECT_EQ(boot(regs, makeRom(), false), HWC_BOOT_NOT_NEEDED);
    EXPECT_EQ(regs.io->dramInit0, 0x001ea9b9u | SST_SGRAM_NUM_CHIPSETS | SST_SGRAM_TYPE_16MBIT);
    EXPECT_EQ(regs.io->pllCtrl1, 0x1234u);
}

TEST(Boot, DoesNothingWithoutATable)
{
    Registers regs;
    auto rom = makeRom();
    rom[0] = 0;

    EXPECT_EQ(boot(regs, rom, false), HWC_BOOT_NO_TABLE);
    EXPECT_EQ(regs.io->pllCtrl1, 0u);
    EXPECT_EQ(regs.io->dramInit0, 0u);
}
