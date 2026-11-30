#include <gtest/gtest.h>

#include <vector>

#include "memtest.h"

namespace {

constexpr FxU32 kSize = 64 * 1024;

// RAM with the faults of a broken board
struct FaultyMemory {
    std::vector<FxU32> words = std::vector<FxU32>(kSize / 4, 0);
    FxU32 addressStuckAt0 = 0;  // address bits that are always 0
    FxU32 addressStuckAt1 = 0;  // address bits that are always 1
    FxU32 addressShort = 0;     // two address bits that are wired together
    FxU32 dataStuckAt1 = 0;     // data lines that always read 1...
    FxU32 dataStuckWord = 0;    // ...on this word of the 128-bit bus
    FxU32 deadCell = ~0u;       // offset of a word that keeps its value

    FxU32 physical(FxU32 offset) const
    {
        offset = (offset & ~addressStuckAt0) | addressStuckAt1;
        if (offset & addressShort)
            offset |= addressShort;
        return offset;
    }

    static FxU32 read(void *ctx, FxU32 offset)
    {
        auto *self = static_cast<FaultyMemory *>(ctx);
        FxU32 value = self->words[self->physical(offset) / 4];
        if ((offset / 4) % MEMTEST_BUS_WORDS == self->dataStuckWord)
            value |= self->dataStuckAt1;
        return value;
    }

    static void write(void *ctx, FxU32 offset, FxU32 value)
    {
        auto *self = static_cast<FaultyMemory *>(ctx);
        FxU32 target = self->physical(offset);
        if (target != self->deadCell)
            self->words[target / 4] = value;
    }

    memtestMemory memory()
    {
        return memtestMemory{ kSize, read, write, this };
    }
};

memtestStep step(memtestKind kind, FxU32 value = 0)
{
    return memtestStep{ kind, value, "" };
}

}  // namespace

TEST(Memtest, PassesOnGoodMemory)
{
    FaultyMemory ram;
    memtestMemory mem = ram.memory();
    memtestStep steps[MEMTEST_DEFAULT_STEPS];
    FxU32 count = memtestDefaultSteps(1234, steps);

    ASSERT_EQ(count, static_cast<FxU32>(MEMTEST_DEFAULT_STEPS));
    for (FxU32 i = 0; i < count; i++) {
        memtestResult result;
        memtestClear(&result);
        EXPECT_TRUE(memtestRun(&mem, &steps[i], &result)) << steps[i].name;
        EXPECT_EQ(result.errorCount, 0u) << steps[i].name;
    }
}

TEST(Memtest, FindsTheStuckDataLine)
{
    FaultyMemory ram;
    ram.dataStuckAt1 = 1u << 5;
    ram.dataStuckWord = 2;
    memtestMemory mem = ram.memory();
    memtestStep dataBus = step(MEMTEST_DATA_BUS);
    memtestResult result;
    memtestClear(&result);

    EXPECT_FALSE(memtestRun(&mem, &dataBus, &result));
    EXPECT_EQ(result.dataBits[0], 0u);
    EXPECT_EQ(result.dataBits[1], 0u);
    EXPECT_EQ(result.dataBits[2], 1u << 5);
    EXPECT_EQ(result.dataBits[3], 0u);
    EXPECT_EQ(result.addressBits, 0u);
}

TEST(Memtest, FindsAnAddressBitStuckAt0)
{
    FaultyMemory ram;
    ram.addressStuckAt0 = 0x100;
    memtestMemory mem = ram.memory();
    memtestStep addressBus = step(MEMTEST_ADDRESS_BUS);
    memtestResult result;
    memtestClear(&result);

    EXPECT_FALSE(memtestRun(&mem, &addressBus, &result));
    EXPECT_EQ(result.addressBits, 0x100u);
    EXPECT_EQ(result.dataBits[0] | result.dataBits[1] | result.dataBits[2] |
                  result.dataBits[3],
              0u);
}

TEST(Memtest, FindsAnAddressBitStuckAt1)
{
    FaultyMemory ram;
    ram.addressStuckAt1 = 0x40;
    memtestMemory mem = ram.memory();
    memtestStep addressBus = step(MEMTEST_ADDRESS_BUS);
    memtestResult result;
    memtestClear(&result);

    EXPECT_FALSE(memtestRun(&mem, &addressBus, &result));
    EXPECT_EQ(result.addressBits, 0x40u);
}

TEST(Memtest, FindsShortedAddressBits)
{
    FaultyMemory ram;
    ram.addressShort = 0x10 | 0x2000;
    memtestMemory mem = ram.memory();
    memtestStep addressBus = step(MEMTEST_ADDRESS_BUS);
    memtestResult result;
    memtestClear(&result);

    EXPECT_FALSE(memtestRun(&mem, &addressBus, &result));
    EXPECT_EQ(result.addressBits, 0x10u | 0x2000u);
}

TEST(Memtest, OwnAddressFindsAliasedWords)
{
    // Fills with the same value everywhere can not see that two offsets are
    // the same word.
    FaultyMemory ram;
    ram.addressStuckAt0 = 0x8000;
    memtestMemory mem = ram.memory();
    memtestStep constant = step(MEMTEST_CONSTANT, 0xa5a5a5a5);
    memtestStep ownAddress = step(MEMTEST_OWN_ADDRESS);
    memtestResult result;

    memtestClear(&result);
    EXPECT_TRUE(memtestRun(&mem, &constant, &result));

    memtestClear(&result);
    EXPECT_FALSE(memtestRun(&mem, &ownAddress, &result));
    EXPECT_EQ(result.errorCount, kSize / 4 / 2);
    EXPECT_EQ(result.firstOffset, 0u);
    EXPECT_EQ(result.reported[0].expected, 0u);
    EXPECT_EQ(result.reported[0].actual, 0x8000u);
}

TEST(Memtest, FindsADeadCell)
{
    FaultyMemory ram;
    ram.deadCell = 0x1234 * 4;
    memtestMemory mem = ram.memory();
    memtestStep zeros = step(MEMTEST_CONSTANT, 0);
    memtestStep ones = step(MEMTEST_CONSTANT, 0xffffffff);
    memtestResult result;
    memtestClear(&result);

    // The cell keeps the 0 of the RAM, so only writing 1s finds it.
    EXPECT_TRUE(memtestRun(&mem, &zeros, &result));
    EXPECT_FALSE(memtestRun(&mem, &ones, &result));
    EXPECT_EQ(result.errorCount, 1u);
    EXPECT_EQ(result.firstOffset, 0x1234u * 4);
    EXPECT_EQ(result.lastOffset, 0x1234u * 4);
    ASSERT_EQ(result.reportedCount, 1u);
    EXPECT_EQ(result.reported[0].offset, 0x1234u * 4);
    EXPECT_EQ(result.reported[0].expected, 0xffffffffu);
    EXPECT_EQ(result.reported[0].actual, 0u);
    EXPECT_EQ(result.dataBits[(0x1234 % MEMTEST_BUS_WORDS)], 0xffffffffu);
}

TEST(Memtest, KeepsTheFirstErrorsAndCountsAll)
{
    FaultyMemory ram;
    ram.dataStuckAt1 = 0x80000000;
    ram.dataStuckWord = 0;
    memtestMemory mem = ram.memory();
    memtestStep zeros = step(MEMTEST_CONSTANT, 0);
    memtestResult result;
    memtestClear(&result);

    EXPECT_FALSE(memtestRun(&mem, &zeros, &result));
    EXPECT_EQ(result.errorCount, kSize / 16);
    EXPECT_EQ(result.reportedCount, static_cast<FxU32>(MEMTEST_MAX_REPORTED));
    EXPECT_EQ(result.reported[1].offset, 16u);
    EXPECT_EQ(result.lastOffset, kSize - 16);
}

TEST(Memtest, RandomPatternDependsOnTheSeed)
{
    FaultyMemory ram;
    memtestMemory mem = ram.memory();
    memtestStep first = step(MEMTEST_RANDOM, 1);
    memtestStep second = step(MEMTEST_RANDOM, 2);
    memtestResult result;
    memtestClear(&result);

    EXPECT_TRUE(memtestRun(&mem, &first, &result));
    std::vector<FxU32> firstContent = ram.words;
    EXPECT_TRUE(memtestRun(&mem, &first, &result));
    EXPECT_EQ(ram.words, firstContent);
    EXPECT_TRUE(memtestRun(&mem, &second, &result));
    EXPECT_NE(ram.words, firstContent);
}
