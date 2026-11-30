#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "memtest.hpp"

namespace {

using memtest::Kind;
using memtest::Result;
using memtest::Step;

constexpr std::uint32_t kSize = 64 * 1024;

// RAM with the faults of a broken board
class FaultyMemory : public memtest::Memory {
public:
    std::vector<std::uint32_t> words = std::vector<std::uint32_t>(kSize / 4, 0);
    std::uint32_t addressStuckAt0 = 0;  // address bits that are always 0
    std::uint32_t addressStuckAt1 = 0;  // address bits that are always 1
    std::uint32_t addressShort = 0;     // two address bits that are wired together
    std::uint32_t dataStuckAt1 = 0;     // data lines that always read 1...
    std::uint32_t dataStuckWord = 0;    // ...on this word of the 128-bit bus
    std::uint32_t deadCell = ~0u;       // offset of a word that keeps its value

    std::uint32_t size() const override { return kSize; }

    std::uint32_t read(std::uint32_t offset) override
    {
        std::uint32_t value = words[physical(offset) / 4];
        if ((offset / 4) % memtest::kBusWords == dataStuckWord)
            value |= dataStuckAt1;
        return value;
    }

    void write(std::uint32_t offset, std::uint32_t value) override
    {
        std::uint32_t target = physical(offset);
        if (target != deadCell)
            words[target / 4] = value;
    }

private:
    std::uint32_t physical(std::uint32_t offset) const
    {
        offset = (offset & ~addressStuckAt0) | addressStuckAt1;
        if (offset & addressShort)
            offset |= addressShort;
        return offset;
    }
};

Result run(FaultyMemory &memory, Kind kind, std::uint32_t value = 0)
{
    return memtest::run(memory, Step{kind, value, ""});
}

}  // namespace

TEST(Memtest, PassesOnGoodMemory)
{
    FaultyMemory memory;

    for (const Step &step : memtest::defaultSteps(1234)) {
        Result result = memtest::run(memory, step);
        EXPECT_TRUE(result.passed()) << step.name;
        EXPECT_TRUE(result.reported.empty()) << step.name;
    }
}

TEST(Memtest, FindsTheStuckDataLine)
{
    FaultyMemory memory;
    memory.dataStuckAt1 = 1u << 5;
    memory.dataStuckWord = 2;

    Result result = run(memory, Kind::DataBus);
    EXPECT_FALSE(result.passed());
    EXPECT_EQ(result.dataBits, (std::array<std::uint32_t, 4>{0, 0, 1u << 5, 0}));
    EXPECT_EQ(result.addressBits, 0u);
}

TEST(Memtest, FindsAnAddressBitStuckAt0)
{
    FaultyMemory memory;
    memory.addressStuckAt0 = 0x100;

    Result result = run(memory, Kind::AddressBus);
    EXPECT_FALSE(result.passed());
    EXPECT_EQ(result.addressBits, 0x100u);
    EXPECT_EQ(result.dataBits, (std::array<std::uint32_t, 4>{}));
}

TEST(Memtest, FindsAnAddressBitStuckAt1)
{
    FaultyMemory memory;
    memory.addressStuckAt1 = 0x40;

    Result result = run(memory, Kind::AddressBus);
    EXPECT_FALSE(result.passed());
    EXPECT_EQ(result.addressBits, 0x40u);
}

TEST(Memtest, FindsShortedAddressBits)
{
    FaultyMemory memory;
    memory.addressShort = 0x10 | 0x2000;

    Result result = run(memory, Kind::AddressBus);
    EXPECT_FALSE(result.passed());
    EXPECT_EQ(result.addressBits, 0x10u | 0x2000u);
}

TEST(Memtest, OwnAddressFindsAliasedWords)
{
    // Fills with the same value everywhere can not see that two offsets are
    // the same word.
    FaultyMemory memory;
    memory.addressStuckAt0 = 0x8000;

    EXPECT_TRUE(run(memory, Kind::Constant, 0xa5a5a5a5).passed());

    Result result = run(memory, Kind::OwnAddress);
    EXPECT_EQ(result.errorCount, kSize / 4 / 2);
    EXPECT_EQ(result.firstOffset, 0u);
    ASSERT_FALSE(result.reported.empty());
    EXPECT_EQ(result.reported[0].expected, 0u);
    EXPECT_EQ(result.reported[0].actual, 0x8000u);
}

TEST(Memtest, FindsADeadCell)
{
    FaultyMemory memory;
    memory.deadCell = 0x1234 * 4;

    // The cell keeps the 0 of the RAM, so only writing 1s finds it.
    EXPECT_TRUE(run(memory, Kind::Constant, 0).passed());

    Result result = run(memory, Kind::Constant, 0xffffffff);
    EXPECT_EQ(result.errorCount, 1u);
    EXPECT_EQ(result.firstOffset, 0x1234u * 4);
    EXPECT_EQ(result.lastOffset, 0x1234u * 4);
    ASSERT_EQ(result.reported.size(), 1u);
    EXPECT_EQ(result.reported[0].offset, 0x1234u * 4);
    EXPECT_EQ(result.reported[0].expected, 0xffffffffu);
    EXPECT_EQ(result.reported[0].actual, 0u);
    EXPECT_EQ(result.dataBits[0x1234 % memtest::kBusWords], 0xffffffffu);
}

TEST(Memtest, KeepsTheFirstErrorsAndCountsAll)
{
    FaultyMemory memory;
    memory.dataStuckAt1 = 0x80000000;
    memory.dataStuckWord = 0;

    Result result = run(memory, Kind::Constant, 0);
    EXPECT_EQ(result.errorCount, kSize / 16);
    EXPECT_EQ(result.reported.size(), memtest::kMaxReported);
    EXPECT_EQ(result.reported[1].offset, 16u);
    EXPECT_EQ(result.lastOffset, kSize - 16);
}

TEST(Memtest, RandomPatternDependsOnTheSeed)
{
    FaultyMemory memory;

    EXPECT_TRUE(run(memory, Kind::Random, 1).passed());
    std::vector<std::uint32_t> firstContent = memory.words;
    EXPECT_TRUE(run(memory, Kind::Random, 1).passed());
    EXPECT_EQ(memory.words, firstContent);
    EXPECT_TRUE(run(memory, Kind::Random, 2).passed());
    EXPECT_NE(memory.words, firstContent);
}
