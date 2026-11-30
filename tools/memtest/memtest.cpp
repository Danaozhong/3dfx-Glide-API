#include "memtest.hpp"

namespace memtest {

namespace {

/// Offset of the word that holds the inverted pattern in the data bus test,
/// in the next 128-bit line, so that a data line that is not connected does
/// not read back the value it just transferred.
constexpr std::uint32_t kDataBusGuardOffset = 16;

constexpr std::uint32_t kAddressPattern = 0xaaaaaaaa;
constexpr std::uint32_t kAddressAntiPattern = 0x55555555;

/// @brief Compares what is read with what is expected, and records failures.
class Checker {
public:
  explicit Checker(Memory &memory) : memory_(memory) {}

  /// @return False if the word does not hold @p expected.
  bool check(std::uint32_t offset, std::uint32_t expected)
  {
    return checkWord(offset, expected, true);
  }

  /// Errors of the address test read back the value of a different word,
  /// which says nothing about the data lines, so they are not added to
  /// Result::dataBits.
  bool checkAddress(std::uint32_t offset)
  {
    return checkWord(offset, kAddressPattern, false);
  }

  Result &result() { return result_; }

private:
  bool checkWord(std::uint32_t offset, std::uint32_t expected, bool dataError)
  {
    std::uint32_t actual = memory_.read(offset);
    if (actual == expected)
      return true;

    if (result_.errorCount == 0 || offset < result_.firstOffset)
      result_.firstOffset = offset;
    if (result_.errorCount == 0 || offset > result_.lastOffset)
      result_.lastOffset = offset;
    result_.errorCount++;
    if (dataError)
      result_.dataBits[(offset / 4) % kBusWords] |= expected ^ actual;
    if (result_.reported.size() < kMaxReported)
      result_.reported.push_back({offset, expected, actual});
    return false;
  }

  Memory &memory_;
  Result result_;
};

/// Walks a 1 and a 0 through every data line of the 128-bit bus.
void testDataBus(Memory &memory, Checker &checker)
{
  if (memory.size() < kDataBusGuardOffset + kBusWords * 4)
    return;

  for (std::uint32_t word = 0; word < kBusWords; word++) {
    std::uint32_t offset = word * 4;

    for (std::uint32_t bit = 0; bit < 32; bit++) {
      std::uint32_t ones = 1u << bit;

      memory.write(offset, ones);
      memory.write(offset + kDataBusGuardOffset, ~ones);
      checker.check(offset, ones);

      memory.write(offset, ~ones);
      memory.write(offset + kDataBusGuardOffset, ones);
      checker.check(offset, ~ones);
    }
  }
}

/// Writes the words at the offsets with a single address bit set, and at
/// offset 0. A stuck address bit makes two of them the same word, a short
/// between two address bits makes a write show up at a third offset.
void testAddressBus(Memory &memory, Checker &checker)
{
  std::uint32_t &addressBits = checker.result().addressBits;
  std::uint32_t size = memory.size();

  if (size < 8)
    return;

  for (std::uint32_t offset = 4; offset < size; offset <<= 1)
    memory.write(offset, kAddressPattern);
  memory.write(0, kAddressAntiPattern);

  // An address bit stuck at 0 makes the write to offset 0 land on its word.
  for (std::uint32_t offset = 4; offset < size; offset <<= 1)
    if (!checker.checkAddress(offset))
      addressBits |= offset;

  memory.write(0, kAddressPattern);

  for (std::uint32_t testOffset = 4; testOffset < size; testOffset <<= 1) {
    memory.write(testOffset, kAddressAntiPattern);

    // Stuck at 1: the write lands on offset 0.
    if (!checker.checkAddress(0))
      addressBits |= testOffset;

    // Shorted to another address bit: the write lands on its word.
    for (std::uint32_t offset = 4; offset < size; offset <<= 1)
      if (offset != testOffset && !checker.checkAddress(offset))
        addressBits |= testOffset | offset;

    memory.write(testOffset, kAddressPattern);
  }
}

/// @brief The values of a fill test, word by word.
class FillPattern {
public:
  explicit FillPattern(const Step &step) : step_(step), random_(seed()) {}

  /// Starts again at the first word.
  void restart() { random_ = seed(); }

  std::uint32_t next(std::uint32_t offset)
  {
    switch (step_.kind) {
    case Kind::Constant:
      return step_.value;
    case Kind::Alternating:
      return (offset / 4) & 1 ? ~step_.value : step_.value;
    case Kind::OwnAddress:
      return offset;
    case Kind::OwnAddressInverted:
      return ~offset;
    case Kind::Random:
    default:
      return nextRandom();
    }
  }

private:
  /// xorshift32 runs into 0 for the seed 0.
  std::uint32_t seed() const { return step_.value ? step_.value : 1; }

  /// xorshift32, every seed but 0 gives a sequence of 2^32 - 1 values.
  std::uint32_t nextRandom()
  {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return random_;
  }

  const Step &step_;
  std::uint32_t random_;
};

/// Writes the whole memory first, and reads it back after, so that a write
/// that lands on a different word is found as well.
void testFill(Memory &memory, const Step &step, Checker &checker)
{
  FillPattern pattern(step);

  for (std::uint32_t offset = 0; offset < memory.size(); offset += 4)
    memory.write(offset, pattern.next(offset));

  pattern.restart();
  for (std::uint32_t offset = 0; offset < memory.size(); offset += 4)
    checker.check(offset, pattern.next(offset));
}

} // namespace

Result run(Memory &memory, const Step &step)
{
  Checker checker(memory);

  switch (step.kind) {
  case Kind::DataBus:
    testDataBus(memory, checker);
    break;
  case Kind::AddressBus:
    testAddressBus(memory, checker);
    break;
  default:
    testFill(memory, step, checker);
    break;
  }
  return checker.result();
}

std::vector<Step> defaultSteps(std::uint32_t seed)
{
  return {
      {Kind::DataBus, 0, "data lines"},
      {Kind::AddressBus, 0, "address lines"},
      {Kind::Constant, 0x00000000, "all 0"},
      {Kind::Constant, 0xffffffff, "all 1"},
      {Kind::Alternating, 0xaaaaaaaa, "checkerboard"},
      {Kind::Alternating, 0x55555555, "inverted checkerboard"},
      {Kind::OwnAddress, 0, "own address"},
      {Kind::OwnAddressInverted, 0, "inverted own address"},
      {Kind::Random, seed, "random"},
  };
}

} // namespace memtest
