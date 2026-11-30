/*
** memtest.c - memory test patterns for the frame buffer of a Voodoo3/4/5
*/
#include <string.h>

#include "memtest.h"

/* Offset of the word that holds the inverted pattern in the data bus test,
 * in the next 128-bit line, so that a data line that is not connected does
 * not read back the value it just transferred. */
#define DATA_BUS_GUARD_OFFSET 16

#define ADDRESS_PATTERN     0xaaaaaaaa
#define ADDRESS_ANTIPATTERN 0x55555555

void
memtestClear(memtestResult *result)
{
  memset(result, 0, sizeof(*result));
}

/* Errors of the address test read back the value of a different word, which
 * says nothing about the data lines, so they are not added to dataBits. */
static void
recordError(memtestResult *result, FxU32 offset, FxU32 expected, FxU32 actual,
            FxBool dataError)
{
  if (result->errorCount == 0 || offset < result->firstOffset)
    result->firstOffset = offset;
  if (result->errorCount == 0 || offset > result->lastOffset)
    result->lastOffset = offset;
  result->errorCount++;
  if (dataError)
    result->dataBits[(offset / 4) % MEMTEST_BUS_WORDS] |= expected ^ actual;

  if (result->reportedCount < MEMTEST_MAX_REPORTED) {
    memtestError *error = &result->reported[result->reportedCount++];
    error->offset = offset;
    error->expected = expected;
    error->actual = actual;
  }
}

static FxBool
checkWord(const memtestMemory *mem, FxU32 offset, FxU32 expected,
          memtestResult *result, FxBool dataError)
{
  FxU32 actual = mem->read(mem->ctx, offset);

  if (actual == expected)
    return FXTRUE;
  recordError(result, offset, expected, actual, dataError);
  return FXFALSE;
}

static FxBool
check(const memtestMemory *mem, FxU32 offset, FxU32 expected,
      memtestResult *result)
{
  return checkWord(mem, offset, expected, result, FXTRUE);
}

static FxBool
checkAddress(const memtestMemory *mem, FxU32 offset, memtestResult *result)
{
  return checkWord(mem, offset, ADDRESS_PATTERN, result, FXFALSE);
}

/* Walks a 1 and a 0 through every data line of the 128-bit bus. */
static void
testDataBus(const memtestMemory *mem, memtestResult *result)
{
  FxU32 word, bit;

  if (mem->size < DATA_BUS_GUARD_OFFSET + MEMTEST_BUS_WORDS * 4)
    return;

  for (word = 0; word < MEMTEST_BUS_WORDS; word++) {
    FxU32 offset = word * 4;

    for (bit = 0; bit < 32; bit++) {
      FxU32 ones = 1u << bit;

      mem->write(mem->ctx, offset, ones);
      mem->write(mem->ctx, offset + DATA_BUS_GUARD_OFFSET, ~ones);
      check(mem, offset, ones, result);

      mem->write(mem->ctx, offset, ~ones);
      mem->write(mem->ctx, offset + DATA_BUS_GUARD_OFFSET, ones);
      check(mem, offset, ~ones, result);
    }
  }
}

/* Writes the words at the offsets with a single address bit set, and at
 * offset 0. A stuck address bit makes two of them the same word, a short
 * between two address bits makes a write show up at a third offset. */
static void
testAddressBus(const memtestMemory *mem, memtestResult *result)
{
  FxU32 offset, testOffset;

  if (mem->size < 8)
    return;

  for (offset = 4; offset < mem->size; offset <<= 1)
    mem->write(mem->ctx, offset, ADDRESS_PATTERN);
  mem->write(mem->ctx, 0, ADDRESS_ANTIPATTERN);

  /* An address bit stuck at 0 makes the write to offset 0 land on its word. */
  for (offset = 4; offset < mem->size; offset <<= 1)
    if (!checkAddress(mem, offset, result))
      result->addressBits |= offset;

  mem->write(mem->ctx, 0, ADDRESS_PATTERN);

  for (testOffset = 4; testOffset < mem->size; testOffset <<= 1) {
    mem->write(mem->ctx, testOffset, ADDRESS_ANTIPATTERN);

    /* Stuck at 1: the write lands on offset 0. */
    if (!checkAddress(mem, 0, result))
      result->addressBits |= testOffset;

    /* Shorted to another address bit: the write lands on its word. */
    for (offset = 4; offset < mem->size; offset <<= 1)
      if (offset != testOffset && !checkAddress(mem, offset, result))
        result->addressBits |= testOffset | offset;

    mem->write(mem->ctx, testOffset, ADDRESS_PATTERN);
  }
}

/* xorshift32, every seed but 0 gives a sequence of 2^32 - 1 values */
static FxU32
nextRandom(FxU32 *state)
{
  FxU32 x = *state;

  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return x;
}

static FxU32
fillValue(const memtestStep *step, FxU32 offset, FxU32 *random)
{
  switch (step->kind) {
  case MEMTEST_CONSTANT:
    return step->value;
  case MEMTEST_ALTERNATING:
    return (offset / 4) & 1 ? ~step->value : step->value;
  case MEMTEST_OWN_ADDRESS:
    return offset;
  case MEMTEST_OWN_ADDRESS_INVERTED:
    return ~offset;
  case MEMTEST_RANDOM:
  default:
    return nextRandom(random);
  }
}

/* Writes the whole memory first, and reads it back after, so that a write
 * that lands on a different word is found as well. */
static void
testFill(const memtestMemory *mem, const memtestStep *step,
         memtestResult *result)
{
  FxU32 seed = step->value ? step->value : 1;
  FxU32 random = seed;
  FxU32 offset;

  for (offset = 0; offset < mem->size; offset += 4)
    mem->write(mem->ctx, offset, fillValue(step, offset, &random));

  random = seed;
  for (offset = 0; offset < mem->size; offset += 4)
    check(mem, offset, fillValue(step, offset, &random), result);
}

FxBool
memtestRun(const memtestMemory *mem, const memtestStep *step,
           memtestResult *result)
{
  FxU32 errorsBefore = result->errorCount;

  switch (step->kind) {
  case MEMTEST_DATA_BUS:
    testDataBus(mem, result);
    break;
  case MEMTEST_ADDRESS_BUS:
    testAddressBus(mem, result);
    break;
  default:
    testFill(mem, step, result);
    break;
  }
  return result->errorCount == errorsBefore;
}

FxU32
memtestDefaultSteps(FxU32 seed, memtestStep steps[MEMTEST_DEFAULT_STEPS])
{
  static const memtestStep defaults[MEMTEST_DEFAULT_STEPS] = {
    { MEMTEST_DATA_BUS, 0, "data lines" },
    { MEMTEST_ADDRESS_BUS, 0, "address lines" },
    { MEMTEST_CONSTANT, 0x00000000, "all 0" },
    { MEMTEST_CONSTANT, 0xffffffff, "all 1" },
    { MEMTEST_ALTERNATING, 0xaaaaaaaa, "checkerboard" },
    { MEMTEST_ALTERNATING, 0x55555555, "inverted checkerboard" },
    { MEMTEST_OWN_ADDRESS, 0, "own address" },
    { MEMTEST_OWN_ADDRESS_INVERTED, 0, "inverted own address" },
    { MEMTEST_RANDOM, 0, "random" },
  };

  memcpy(steps, defaults, sizeof(defaults));
  steps[MEMTEST_DEFAULT_STEPS - 1].value = seed;
  return MEMTEST_DEFAULT_STEPS;
}
