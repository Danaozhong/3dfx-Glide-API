#ifndef _CARD_H_
#define _CARD_H_

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include <3dfx.h>
#include <h3defs.h>
#include <h3regs.h>

#include "hwcbios.h"
#include "hwcboot.h"

#ifdef __linux__
#include <filesystem>
namespace fs = std::filesystem;
#endif

constexpr std::uint32_t kVendor3dfx = 0x121a;

/// PCI device IDs of the chips with this memory controller
constexpr std::uint32_t kDeviceBanshee = 0x0003;
constexpr std::uint32_t kDeviceNapalmMin = 0x0006;
constexpr std::uint32_t kDeviceNapalmMax = 0x000f;

/// @brief A BAR of a card, mapped into virtual memory.
///
/// The class automatically releases the mapping when destroyed,
/// and is therefore not copyable, only moveable.
struct Mapping {
  /// Only call with an area that is already mapped.
  Mapping(void *addr, std::size_t size) : addr_(addr), size_(size) {}

  Mapping(Mapping &&other) noexcept
      : addr_(std::exchange(other.addr_, nullptr)), size_(std::exchange(other.size_, 0))
  {
  }
  Mapping &operator=(Mapping &&other) noexcept
  {
    std::swap(addr_, other.addr_);
    std::swap(size_, other.size_);
    return *this;
  }
  Mapping(const Mapping &) = delete;
  Mapping &operator=(const Mapping &) = delete;

  /// The destructor automatically releases the mapping. Implementation is in the
  /// platform-specific cpp file.
  ~Mapping();

  volatile std::uint32_t *words() const { return static_cast<volatile std::uint32_t *>(addr_); }
  std::size_t size() const { return size_; }

  /// The virtual address of the BAR mapping
  void *addr_ = nullptr;

  /// The length of the mapped memory region
  std::size_t size_ = 0;
};

class Card {
public:
  /**
   * @brief Finds a card.
   *
   * Checks the PCI devices one by one, and returns the first instance of a 3dfx
   * card.
   * @param[in] name The PCI address, e.g. 0000:01:00.0, or no value for the
   * first card.
   * @return The card.
   */
  static std::optional<Card> find(const std::optional<std::string> &name);

#ifdef __linux__
  /**
   * @brief Constructor for environments that use file paths (e.g. Linux).
   */
  Card(fs::path dir, std::uint32_t deviceId) : dir_(std::move(dir)), deviceId_(deviceId) {}
#endif

#ifdef __DJGPP__
  /// Constructor for environments that use device number (DOS).
  Card(std::uint32_t deviceNumber, std::uint32_t deviceId)
      : deviceNumber_(deviceNumber), deviceId_(deviceId)
  {
  }
#endif

  /**
   * @brief Returns a human-readable name of the card.
   */
  std::string name() const;

  /**
   * @brief Returns the PCI device ID.
   */
  std::uint32_t deviceId() const { return deviceId_; }

  /**
   * @brief Returns true if this card is a Napalm (Voodoo4 or 5).
   */
  bool isNapalm() const { return deviceId_ >= kDeviceNapalmMin && deviceId_ <= kDeviceNapalmMax; }

  /// @return The kernel driver of the card, empty if no driver is bound.
  std::string driver() const;

  bool checkPreconditions() const;

  /**
   * @brief Maps the BAR0 (MMIO), BAR1 (LFB) and BAR2 (I/O) of the video card.
   *
   * Maps the registers and the frame buffer, and enables the memory
   * decoding if the firmware left it disabled.
   * @return False on failure.
   */
  bool map();

  SstIORegs &regs() const { return *reinterpret_cast<SstIORegs *>(io_->words()); }
  SstCRegs &cmdRegs() const
  {
    return *reinterpret_cast<SstCRegs *>(io_->words() + SST_CMDAGP_OFFSET / sizeof(std::uint32_t));
  }
  volatile std::uint32_t *frameBuffer() const { return frameBuffer_->words(); }
  std::size_t frameBufferSize() const { return frameBuffer_->size(); }

  /// @brief Boots the card with the configuration table of its BIOS, if the
  /// BIOS did not do it.
  /// @return What was done.
  hwcBootResult boot() const;

  /// @return The configuration table of the BIOS, no value if the ROM has none.
  std::optional<hwcBiosCfg> biosCfg() const;

  /**
   * @brief Memory size per chip, from the strapping of the memory controller.
   * @return The size in bytes, 0 if the memory is not set up.
   */
  std::uint32_t memorySize() const
  {
    const SstIORegs &io = regs();
    std::uint32_t dramInit0 = io.dramInit0;
    std::uint32_t dramInit1 = io.dramInit1;
    std::uint32_t chips = (dramInit0 & SST_SGRAM_NUM_CHIPSETS) ? 8 : 4;
    std::uint32_t mbits = 0;

    if (isNapalm()) {
      switch (dramInit0 & SST_H5_SGRAM_TYPE) {
      case SST_SGRAM_TYPE_8MBIT: mbits = 8; break;
      case SST_SGRAM_TYPE_16MBIT: mbits = 16; break;
      case SST_SGRAM_TYPE_32MBIT: mbits = 32; break;
      case SST_SGRAM_TYPE_64MBIT: mbits = 64; break;
      case SST_SGRAM_TYPE_128MBIT: mbits = 128; break;
      default: return 0;
      }
    } else if (dramInit1 & SST_MCTL_TYPE_SDRAM) {
      chips = 8;
      mbits = 16;
    } else {
      switch (dramInit0 & SST_SGRAM_TYPE) {
      case SST_SGRAM_TYPE_8MBIT: mbits = 8; break;
      case SST_SGRAM_TYPE_16MBIT: mbits = 16; break;
      default: return 0;
      }
    }
    return chips * mbits / 8 << 20;
  }

  static bool isFirstFunction(const std::string &device)
  {
    return device.size() >= 2 && device.compare(device.size() - 2, 2, ".0") == 0;
  }

  static bool isSupported(std::uint32_t deviceId)
  {
    return deviceId >= kDeviceBanshee && deviceId <= kDeviceNapalmMax;
  }

  /**
   * @brief Sets the memory space bit of the PCI command register.
   *
   * Writes the configuration space directly. Enabling the device through
   * sysfs "enable" changes its power state to D0 first, which leaves a
   * Banshee behind a PCIe to PCI bridge inaccessible.
   * TODO: This claim is not verified, sysfs enable should be tested again.
   *
   * @return False if the configuration space can not be accessed.
   */
  bool enableMemoryDecoding() const;

private:
#ifdef __linux__
  // The path of the device (Linux only)
  fs::path dir_;
#elif defined(__DJGPP__)
  // The PCI device number (DOS only)
  std::uint32_t deviceNumber_;
#endif

  std::uint32_t deviceId_;
  std::optional<Mapping> io_;
  std::optional<Mapping> frameBuffer_;
};

#endif // _CARD_H_
