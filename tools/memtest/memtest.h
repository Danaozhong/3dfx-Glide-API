/*
** memtest.h - memory test patterns for the frame buffer of a Voodoo3/4/5
**
** The tests only see the memory through memtestMemory, so they run the same
** on the mapped frame buffer of a card and on a buffer in RAM.
*/
#ifndef MEMTEST_H
#define MEMTEST_H

#include <3dfx.h>

/* Failures that are kept with their address, the rest is only counted */
#define MEMTEST_MAX_REPORTED 16

/* The memory interface is 128 bits wide, so every 16 bytes are one access,
 * and the 32-bit word at offset 4 * w of it is on the data lines
 * 32 * w to 32 * w + 31. */
#define MEMTEST_BUS_WORDS 4

/* Number of tests of memtestDefaultSteps() */
#define MEMTEST_DEFAULT_STEPS 9

/**
 * @brief The memory under test.
 *
 * Offsets are in bytes, and multiples of 4.
 */
typedef struct memtestMemory_s {
  FxU32 size;   /* in bytes, a multiple of 16 */
  FxU32 (*read)(void *ctx, FxU32 offset);
  void (*write)(void *ctx, FxU32 offset, FxU32 value);
  void *ctx;
} memtestMemory;

/** @brief A failed read. */
typedef struct memtestError_s {
  FxU32 offset;
  FxU32 expected;
  FxU32 actual;
} memtestError;

/** @brief Results of one test. */
typedef struct memtestResult_s {
  FxU32 errorCount;
  /* Data lines that read back wrong, per word of the 128-bit bus. Not set by
   * the address test. */
  FxU32 dataBits[MEMTEST_BUS_WORDS];
  /* Address bits that are stuck or shorted, as an offset mask */
  FxU32 addressBits;
  FxU32 firstOffset;
  FxU32 lastOffset;
  FxU32 reportedCount;
  memtestError reported[MEMTEST_MAX_REPORTED];
} memtestResult;

typedef enum {
  MEMTEST_DATA_BUS,       /* walking 1 and walking 0 on every data line */
  MEMTEST_ADDRESS_BUS,    /* every address bit alone */
  MEMTEST_CONSTANT,       /* value on every word */
  MEMTEST_ALTERNATING,    /* value and ~value on alternating words */
  MEMTEST_OWN_ADDRESS,    /* every word holds its offset */
  MEMTEST_OWN_ADDRESS_INVERTED,
  MEMTEST_RANDOM          /* reproducible pseudo random values from value */
} memtestKind;

/** @brief One test of a test sequence. */
typedef struct memtestStep_s {
  memtestKind kind;
  FxU32 value;
  const char *name;
} memtestStep;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Clears a result.
 * @param[out] result The result.
 */
void memtestClear(memtestResult *result);

/**
 * @brief Runs one test over the whole memory.
 *
 * The test overwrites the memory.
 *
 * @param[in] mem The memory.
 * @param[in] step The test, and its value.
 * @param[in,out] result The failures are added to it.
 * @return FXTRUE if the test found no failure.
 */
FxBool memtestRun(const memtestMemory *mem, const memtestStep *step,
                  memtestResult *result);

/**
 * @brief The default test sequence.
 *
 * The data and address lines first, so that a broken line shows up as such,
 * and not as failures all over the memory. Then fills of the whole memory.
 *
 * @param[in] seed Seed of the random pattern.
 * @param[out] steps The tests.
 * @return Number of tests.
 */
FxU32 memtestDefaultSteps(FxU32 seed, memtestStep steps[MEMTEST_DEFAULT_STEPS]);

#ifdef __cplusplus
}
#endif

#endif /* MEMTEST_H */
