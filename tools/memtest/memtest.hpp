/**
 * @file
 * @brief Memory test patterns for the frame buffer of a Voodoo3/4/5.
 *
 * The tests only see the memory through memtest::Memory, so they run the
 * same on the mapped frame buffer of a card and on a buffer in RAM.
 */
#ifndef MEMTEST_HPP
#define MEMTEST_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace memtest {

/// Failures that are kept with their address, the rest is only counted.
constexpr std::size_t kMaxReported = 16;

/// The memory interface is 128 bits wide, so every 16 bytes are one access,
/// and the 32-bit word at offset 4 * w of it is on the data lines
/// 32 * w to 32 * w + 31.
constexpr std::uint32_t kBusWords = 4;

/// @brief The memory under test. Offsets are in bytes, and multiples of 4.
class Memory {
public:
  virtual ~Memory() = default;

  /// @return The size in bytes, a multiple of 16.
  virtual std::uint32_t size() const = 0;
  virtual std::uint32_t read(std::uint32_t offset) = 0;
  virtual void write(std::uint32_t offset, std::uint32_t value) = 0;
};

/// @brief A failed read.
struct Error {
  std::uint32_t offset = 0;
  std::uint32_t expected = 0;
  std::uint32_t actual = 0;
};

/// @brief Results of a test.
struct Result {
  std::uint32_t errorCount = 0;
  /// Data lines that read back wrong, per word of the 128-bit bus. Not set
  /// by the address test.
  std::array<std::uint32_t, kBusWords> dataBits{};
  /// Address bits that are stuck or shorted, as an offset mask.
  std::uint32_t addressBits = 0;
  std::uint32_t firstOffset = 0;
  std::uint32_t lastOffset = 0;
  /// The first kMaxReported failures.
  std::vector<Error> reported;

  bool passed() const { return errorCount == 0; }
};

enum class Kind {
  DataBus,             ///< walking 1 and walking 0 on every data line
  AddressBus,          ///< every address bit alone
  Constant,            ///< value on every word
  Alternating,         ///< value and ~value on alternating words
  OwnAddress,          ///< every word holds its offset
  OwnAddressInverted,  ///< every word holds ~offset
  Random,              ///< reproducible pseudo random values, seeded by value
};

/// @brief One test of a test sequence.
struct Step {
  Kind kind;
  std::uint32_t value = 0;
  std::string_view name;
};

/**
 * @brief Runs one test over the whole memory. The test overwrites the memory.
 * @param[in,out] memory The memory.
 * @param[in] step The test, and its value.
 * @return The failures.
 */
Result run(Memory &memory, const Step &step);

/**
 * @brief The default test sequence.
 *
 * The data and address lines first, so that a broken line shows up as such,
 * and not as failures all over the memory. Then fills of the whole memory.
 *
 * @param[in] seed Seed of the random pattern.
 */
std::vector<Step> defaultSteps(std::uint32_t seed);

} // namespace memtest

#endif // MEMTEST_HPP
