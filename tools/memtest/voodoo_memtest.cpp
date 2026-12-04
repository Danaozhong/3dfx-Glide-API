/**
 * @file
 * @brief Tests the frame buffer memory of a Voodoo3/4/5 (Linux).
 *
 * The card is accessed through sysfs, which needs root rights, but neither
 * Glide nor a kernel driver. If the video BIOS did not boot the card, it is
 * booted with the configuration table of its BIOS (voodoo_hwinit), like
 * Glide does. The test changes the memory, its content is saved before and
 * restored after.
 *
 * On a Voodoo5 5500, only the memory of the first chip is tested.
 */
#include <algorithm>
#include <array>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <getopt.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <3dfx.h>
#include <h3defs.h>
#include <h3regs.h>

#include "hwcsysfs.h"
#include "memtest.h"

namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t kVendor3dfx = 0x121a;

/// PCI device IDs of the chips with this memory controller
constexpr std::uint32_t kDeviceBanshee = 0x0003;
constexpr std::uint32_t kDeviceNapalmMin = 0x0006;
constexpr std::uint32_t kDeviceNapalmMax = 0x000f;

/// Kernel drivers that use the frame buffer themselves. The 3dfx driver of
/// Device3Dfx only maps the card for Glide.
constexpr std::array<std::string_view, 2> kFrameBufferDrivers{"tdfxfb", "tdfx"};

/// lfbMemoryConfig with the tiled region beginning at the last page, so that
/// the whole frame buffer aperture is linear. Voodoo3 has 13 bits for it.
constexpr std::uint32_t kLinearLfbNapalm = SST_RAW_LFB_TILE_BEGIN_PAGE;
constexpr std::uint32_t kLinearLfbVoodoo3 = SST_RAW_LFB_TILE_BEGIN_PAGE & 0x1fff;

enum ExitCode : int {
  kExitPassed = 0,
  kExitFailed = 1,
  kExitError = 2,
};

volatile std::sig_atomic_t interrupted = 0;

void onInterrupt(int) { interrupted = 1; }

std::string hex(std::uint32_t value)
{
  std::ostringstream out;
  out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
  return out.str();
}

std::optional<unsigned long long> readSysfsHex(const fs::path &dir, const char *name)
{
  unsigned long long value = 0;
  if (!hwcSysfsReadHex(dir.c_str(), name, &value))
    return std::nullopt;
  return value;
}

/// @brief A BAR of a card, mapped through its sysfs resource file.
class Mapping {
public:
  /**
   * @brief Maps a sysfs resource file.
   * @param[in] file The file, e.g. /sys/bus/pci/devices/0000:01:00.0/resource1.
   * @return The mapping, no value on failure.
   */
  static std::optional<Mapping> open(const fs::path &file)
  {
    int fd = ::open(file.c_str(), O_RDWR | O_SYNC);
    if (fd < 0) {
      std::cerr << file.string() << ": " << std::strerror(errno) << '\n';
      return std::nullopt;
    }

    struct stat st{};
    void *addr = MAP_FAILED;
    std::size_t size = 0;
    if (fstat(fd, &st) == 0 && st.st_size > 0) {
      size = static_cast<std::size_t>(st.st_size);
      addr = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
    ::close(fd);
    if (addr == MAP_FAILED) {
      std::cerr << file.string() << ": can not map: " << std::strerror(errno) << '\n';
      return std::nullopt;
    }
    return Mapping(addr, size);
  }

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

  ~Mapping()
  {
    if (addr_)
      munmap(addr_, size_);
  }

  volatile std::uint32_t *words() const { return static_cast<volatile std::uint32_t *>(addr_); }
  std::size_t size() const { return size_; }

private:
  Mapping(void *addr, std::size_t size) : addr_(addr), size_(size) {}

  void *addr_ = nullptr;
  std::size_t size_ = 0;
};

/// @brief A Voodoo3/4/5, with its registers and frame buffer mapped.
class Card {
public:
  /**
   * @brief Finds a card.
   *
   * Checks the PCI devices one by one, for the first function of a supported
   * 3dfx chip; the second chip of a Voodoo5 is function 1.
   *
   * @param[in] name The PCI address, e.g. 0000:01:00.0, or no value for the
   * first card.
   * @return The card, not mapped yet.
   */
  static std::optional<Card> find(const std::optional<std::string> &name)
  {
    std::error_code error;
    for (const auto &entry : fs::directory_iterator(HWC_SYSFS_PCI_DEVICES, error)) {
      std::string device = entry.path().filename().string();
      if (name ? device != *name : !isFirstFunction(device))
        continue;

      auto vendor = readSysfsHex(entry.path(), "vendor");
      auto deviceId = readSysfsHex(entry.path(), "device");
      if (vendor == kVendor3dfx && deviceId && isSupported(static_cast<std::uint32_t>(*deviceId)))
        return Card(entry.path(), static_cast<std::uint32_t>(*deviceId));
    }
    if (error)
      std::cerr << HWC_SYSFS_PCI_DEVICES << ": " << error.message() << '\n';
    return std::nullopt;
  }

  std::string name() const { return dir_.filename().string(); }
  std::uint32_t deviceId() const { return deviceId_; }
  bool isNapalm() const { return deviceId_ >= kDeviceNapalmMin && deviceId_ <= kDeviceNapalmMax; }

  /// @return The kernel driver of the card, empty if no driver is bound.
  std::string driver() const
  {
    std::error_code error;
    fs::path link = fs::read_symlink(dir_ / "driver", error);
    return error ? std::string() : link.filename().string();
  }

  /// @brief Maps the registers and the frame buffer, and enables the memory
  /// decoding if the firmware left it disabled.
  /// @return False on failure.
  bool map()
  {
    if (!enableMemoryDecoding())
      return false;

    io_ = Mapping::open(dir_ / "resource0");
    frameBuffer_ = Mapping::open(dir_ / "resource1");
    return io_ && frameBuffer_ && io_->size() >= SST_CMDAGP_OFFSET + sizeof(SstCRegs);
  }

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
  hwcBootResult boot() const { return hwcSysfsBoot(dir_.c_str(), &regs(), isNapalm()); }

  /// @return The configuration table of the BIOS, no value if the ROM has none.
  std::optional<hwcBiosCfg> biosCfg() const
  {
    FxU8 *rom = nullptr;
    FxU32 romSize = 0;
    if (!hwcSysfsReadRom(dir_.c_str(), &rom, &romSize))
      return std::nullopt;
    hwcBiosCfg cfg{};
    bool parsed = hwcBiosParseCfg(rom, romSize, isNapalm() ? FXTRUE : FXFALSE, &cfg);
    std::free(rom);
    if (!parsed)
      return std::nullopt;
    return cfg;
  }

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

private:
  Card(fs::path dir, std::uint32_t deviceId) : dir_(std::move(dir)), deviceId_(deviceId) {}

  /**
   * @brief Sets the memory space bit of the PCI command register.
   *
   * Writes the configuration space directly. Enabling the device through
   * sysfs "enable" changes its power state to D0 first, which leaves a
   * Banshee behind a PCIe to PCI bridge inaccessible.
   *
   * @return False if the configuration space can not be accessed.
   */
  bool enableMemoryDecoding() const
  {
    constexpr std::streamoff kCommandOffset = 0x04;
    constexpr unsigned char kMemorySpace = 0x02;

    fs::path file = dir_ / "config";
    std::fstream config(file, std::ios::in | std::ios::out | std::ios::binary);
    unsigned char command[2] = {};
    if (!config.seekg(kCommandOffset).read(reinterpret_cast<char *>(command), sizeof(command))) {
      std::cerr << file.string() << ": can not read the command register\n";
      return false;
    }
    if (command[0] == 0xff && command[1] == 0xff) {
      std::cerr << "The card does not respond, its configuration space reads 0xffff.\n";
      return false;
    }
    if (command[0] & kMemorySpace)
      return true;

    command[0] |= kMemorySpace;
    if (!config.seekp(kCommandOffset).write(reinterpret_cast<char *>(command), sizeof(command))) {
      std::cerr << file.string() << ": can not write the command register\n";
      return false;
    }
    return true;
  }

  static bool isFirstFunction(const std::string &device)
  {
    return device.size() >= 2 && device.compare(device.size() - 2, 2, ".0") == 0;
  }

  static bool isSupported(std::uint32_t deviceId)
  {
    return deviceId >= kDeviceBanshee && deviceId <= kDeviceNapalmMax;
  }

  fs::path dir_;
  std::uint32_t deviceId_;
  std::optional<Mapping> io_;
  std::optional<Mapping> frameBuffer_;
};

/**
 * @brief Accesses to the frame buffer, paced by the PCI FIFO of the chip.
 *
 * Writes wait for free entries in the FIFO, reads until the chip is idle, so
 * that the chip never has to retry an access. Some PCIe to PCI bridges, like
 * the ASM1083, do not cope with the retries: they lose the writes, return
 * 0xffffffff for the reads, and in the end the link is reset.
 */
class PacedFrameBuffer {
public:
  PacedFrameBuffer(SstIORegs &regs, volatile std::uint32_t *words) : regs_(regs), words_(words) {}

  /// @return True once the chip stayed busy for a whole wait. It is not
  /// waited for any more then.
  bool stuck() const { return stuck_; }

  std::uint32_t read(std::size_t index)
  {
    waitFor([](std::uint32_t status) { return (status & SST_BUSY) == 0; });
    freeEntries_ = 0;
    return words_[index];
  }

  void write(std::size_t index, std::uint32_t value)
  {
    if (freeEntries_ == 0)
      freeEntries_ = waitFor([](std::uint32_t status) { return (status & SST_PCIFIFO_FREE) != 0; }) &
                     SST_PCIFIFO_FREE;
    if (freeEntries_ > 0)
      freeEntries_--;
    words_[index] = value;
  }

private:
  /// Polls of the status register before an access is made anyway, about a
  /// second
  static constexpr int kMaxPolls = 1000000;

  /// @return The last status.
  template <typename Ready> std::uint32_t waitFor(Ready ready)
  {
    std::uint32_t status = regs_.status;
    if (stuck_)
      return status;
    for (int poll = 0; poll < kMaxPolls && !ready(status); poll++)
      status = regs_.status;
    stuck_ = !ready(status);
    return status;
  }

  SstIORegs &regs_;
  volatile std::uint32_t *words_;
  std::uint32_t freeEntries_ = 0;
  bool stuck_ = false;
};

/// @brief The frame buffer of a card, as memory under test.
class FrameBufferMemory : public memtest::Memory {
public:
  FrameBufferMemory(PacedFrameBuffer &frameBuffer, std::uint32_t size)
      : frameBuffer_(frameBuffer), size_(size)
  {
  }

  std::uint32_t size() const override { return size_; }
  std::uint32_t read(std::uint32_t offset) override { return frameBuffer_.read(offset / 4); }
  void write(std::uint32_t offset, std::uint32_t value) override
  {
    frameBuffer_.write(offset / 4, value);
  }

private:
  PacedFrameBuffer &frameBuffer_;
  std::uint32_t size_;
};

/// @brief Makes the whole frame buffer aperture linear while it exists.
class LinearFrameBuffer {
public:
  LinearFrameBuffer(SstIORegs &regs, bool isNapalm) : regs_(regs), saved_(regs.lfbMemoryConfig)
  {
    regs_.lfbMemoryConfig = isNapalm ? kLinearLfbNapalm : kLinearLfbVoodoo3;
  }
  ~LinearFrameBuffer() { regs_.lfbMemoryConfig = saved_; }

  LinearFrameBuffer(const LinearFrameBuffer &) = delete;
  LinearFrameBuffer &operator=(const LinearFrameBuffer &) = delete;

private:
  SstIORegs &regs_;
  std::uint32_t saved_;
};

/// @brief Saves the content of the memory, and restores it when destroyed.
class SavedContent {
public:
  SavedContent(PacedFrameBuffer &frameBuffer, std::uint32_t size)
      : frameBuffer_(frameBuffer), saved_(size / 4)
  {
    for (std::size_t i = 0; i < saved_.size(); i++)
      saved_[i] = frameBuffer_.read(i);
  }
  ~SavedContent()
  {
    for (std::size_t i = 0; i < saved_.size(); i++)
      frameBuffer_.write(i, saved_[i]);
  }

  SavedContent(const SavedContent &) = delete;
  SavedContent &operator=(const SavedContent &) = delete;

private:
  PacedFrameBuffer &frameBuffer_;
  std::vector<std::uint32_t> saved_;
};

struct Options {
  std::optional<std::string> device;
  std::uint32_t passes = 1;
  std::uint32_t seed = 1;
  bool force = false;
  bool boot = true;
  bool info = false;
  bool probe = false;
  bool keepGoing = false;
  bool help = false;
  /// Offset and size in bytes of the memory to print.
  std::optional<std::pair<std::uint32_t, std::uint32_t>> dump;
};

void printUsage(const char *program)
{
  std::cout
      << "Usage: " << program << " [options]\n"
      << "Tests the frame buffer memory of a Voodoo3/4/5. Needs root rights.\n"
      << "\n"
      << "  -d, --device <pci address>  the card, e.g. 0000:01:00.0, default is the first\n"
      << "  -n, --passes <n>            repeats the tests, default 1\n"
      << "  -s, --seed <n>              seed of the random pattern, default 1, changes per pass\n"
      << "  -f, --force                 runs even if a frame buffer driver uses the card\n"
      << "  -b, --no-boot               does not boot a card that its BIOS did not boot\n"
      << "  -i, --info                  only prints the registers and the BIOS table, changes\n"
      << "                              nothing\n"
      << "  -p, --probe                 only a few single accesses to the frame buffer, with\n"
      << "                              the status of the chip after each\n"
      << "  -k, --keep-going            runs all tests, also after the first failed one\n"
      << "  -D, --dump <offset>:<bytes> only prints that part of the memory as words, changes\n"
      << "                              nothing\n"
      << "  -h, --help                  this help\n"
      << "\n"
      << "Exit code 0 if the memory passed, 1 if it failed, 2 on other errors.\n";
}

/// @return The options, no value if they are invalid.
std::optional<Options> parseOptions(int argc, char **argv)
{
  static const option longOptions[] = {
      {"device", required_argument, nullptr, 'd'},
      {"passes", required_argument, nullptr, 'n'},
      {"seed", required_argument, nullptr, 's'},
      {"force", no_argument, nullptr, 'f'},
      {"no-boot", no_argument, nullptr, 'b'},
      {"info", no_argument, nullptr, 'i'},
      {"probe", no_argument, nullptr, 'p'},
      {"keep-going", no_argument, nullptr, 'k'},
      {"dump", required_argument, nullptr, 'D'},
      {"help", no_argument, nullptr, 'h'},
      {nullptr, 0, nullptr, 0},
  };
  Options options;
  int opt = 0;
  char *end = nullptr;

  while ((opt = getopt_long(argc, argv, "d:n:s:fbipkD:h", longOptions, nullptr)) != -1) {
    switch (opt) {
    case 'd': options.device = optarg; break;
    case 'n': options.passes = static_cast<std::uint32_t>(std::strtoul(optarg, nullptr, 0)); break;
    case 's': options.seed = static_cast<std::uint32_t>(std::strtoul(optarg, nullptr, 0)); break;
    case 'f': options.force = true; break;
    case 'b': options.boot = false; break;
    case 'i': options.info = true; break;
    case 'p': options.probe = true; break;
    case 'k': options.keepGoing = true; break;
    case 'D': {
      auto offset = static_cast<std::uint32_t>(std::strtoul(optarg, &end, 0));
      if (*end != ':')
        return std::nullopt;
      auto bytes = static_cast<std::uint32_t>(std::strtoul(end + 1, nullptr, 0));
      options.dump = std::make_pair(offset, bytes);
      break;
    }
    case 'h': options.help = true; break;
    default: return std::nullopt;
    }
  }
  return options;
}

void printBootResult(hwcBootResult result)
{
  std::cout << "Boot:        ";
  switch (result) {
  case HWC_BOOT_DONE:
    std::cout << "booted with the configuration table of the BIOS\n";
    break;
  case HWC_BOOT_NOT_NEEDED:
    std::cout << "already booted by the BIOS\n";
    break;
  case HWC_BOOT_NO_ROM:
    std::cout << "can not read the ROM, the card is used as it is\n";
    break;
  case HWC_BOOT_NO_TABLE:
  default:
    std::cout << "no usable configuration table in the ROM, the card is used as it is\n";
    break;
  }
}

/// @brief Prints the registers of a command FIFO, and the words around its
/// read pointer.
void printCmdFifo(const Card &card, const char *name, CmdFifo &fifo)
{
  constexpr std::uint32_t kWordsAround = 8;

  std::uint32_t readPtr = fifo.readPtrL;
  std::cout << name << ":   baseAddr " << hex(fifo.baseAddrL) << ", baseSize " << hex(fifo.baseSize)
            << ", readPtr " << hex(readPtr) << ", aMin " << hex(fifo.aMin) << ", aMax "
            << hex(fifo.aMax) << ", depth " << hex(fifo.depth) << ", holeCount "
            << hex(fifo.holeCount) << '\n';
  if (readPtr == 0)
    return;

  std::uint32_t index = readPtr / sizeof(std::uint32_t);
  std::uint32_t first = index > kWordsAround ? index - kWordsAround : 0;
  std::uint32_t end = index + kWordsAround;
  if (end > card.frameBufferSize() / sizeof(std::uint32_t))
    return;
  for (std::uint32_t word = first; word < end; word++)
    std::cout << (word == index ? "  > " : "    ") << hex(word * sizeof(std::uint32_t)) << ": "
              << hex(card.frameBuffer()[word]) << '\n';
}

/// @brief Prints the registers of the card and the table of its BIOS.
void printInfo(const Card &card)
{
  SstIORegs &regs = card.regs();
  std::cout << "status:      " << hex(regs.status) << '\n'
            << "pciInit0:    " << hex(regs.pciInit0) << '\n'
            << "vgaInit0:    " << hex(regs.vgaInit0) << '\n'
            << "vgaInit1:    " << hex(regs.vgaInit1) << '\n'
            << "miscInit0:   " << hex(regs.miscInit0) << '\n'
            << "miscInit1:   " << hex(regs.miscInit1) << '\n'
            << "dramInit0:   " << hex(regs.dramInit0) << '\n'
            << "dramInit1:   " << hex(regs.dramInit1) << '\n'
            << "strapInfo:   " << hex(regs.strapInfo) << '\n'
            << "pllCtrl0:    " << hex(regs.pllCtrl0) << ", " << hwcBiosPllToKHz(regs.pllCtrl0)
            << " kHz\n"
            << "pllCtrl1:    " << hex(regs.pllCtrl1) << ", " << hwcBiosPllToKHz(regs.pllCtrl1)
            << " kHz\n"
            << "pllCtrl2:    " << hex(regs.pllCtrl2) << '\n'
            << "Memory size: " << (card.memorySize() >> 20) << " MB, aperture "
            << (card.frameBufferSize() >> 20) << " MB\n"
            << "lfbMemoryConfig: " << hex(regs.lfbMemoryConfig) << '\n';
  printCmdFifo(card, "cmdFifo0", card.cmdRegs().cmdFifo0);
  printCmdFifo(card, "cmdFifo1", card.cmdRegs().cmdFifo1);

  std::optional<hwcBiosCfg> cfg = card.biosCfg();
  if (!cfg) {
    std::cout << "BIOS table:  none\n";
    return;
  }
  std::cout << "BIOS table:  dramInit0 " << hex(cfg->dramInit0) << ", dramInit1 "
            << hex(cfg->dramInit1) << ", pllCtrl1 " << hex(cfg->pllCtrl1) << " ("
            << hwcBiosPllToKHz(cfg->pllCtrl1) << " kHz), pllCtrl2 " << hex(cfg->pllCtrl2)
            << ", sgramMode " << hex(cfg->sgramMode) << '\n'
            << "             miscInit0 " << hex(cfg->miscInit0) << ", miscInit1 "
            << hex(cfg->miscInit1) << ", pciInit0 " << hex(cfg->pciInit0) << '\n'
            << "BIOS ran:    " << (hwcBootNeeded(&regs, &*cfg) ? "no" : "yes") << '\n';
}

void printResult(const memtest::Result &result)
{
  std::cout << "    " << result.errorCount << " errors at " << hex(result.firstOffset) << " to "
            << hex(result.lastOffset) << '\n';
  for (const auto &error : result.reported)
    std::cout << "    " << hex(error.offset) << ": wrote " << hex(error.expected) << ", read "
              << hex(error.actual) << '\n';
  for (std::uint32_t word = 0; word < memtest::kBusWords; word++)
    if (result.dataBits[word])
      std::cout << "    data lines " << std::setw(3) << word * 32 << '-' << std::setw(3)
                << word * 32 + 31 << ": " << hex(result.dataBits[word]) << " failed\n";
  if (result.addressBits)
    std::cout << "    address bits: " << hex(result.addressBits) << " failed\n";
}

/// @return The number of failed tests.
std::uint32_t runTests(memtest::Memory &memory, const Options &options)
{
  std::uint32_t failed = 0;

  for (std::uint32_t pass = 0; pass < options.passes && !interrupted; pass++) {
    if (options.passes > 1)
      std::cout << "Pass " << pass + 1 << " of " << options.passes << '\n';

    for (const auto &step : memtest::defaultSteps(options.seed + pass)) {
      if (interrupted)
        break;
      std::cout << "  " << std::left << std::setw(22) << step.name << std::right << ' '
                << std::flush;
      memtest::Result result = memtest::run(memory, step);
      if (result.passed()) {
        std::cout << "passed\n";
      } else {
        std::cout << "FAILED\n";
        printResult(result);
        failed++;
        if (!options.keepGoing)
          return failed;
      }
    }
  }
  return failed;
}

/// @brief Reads a word of the frame buffer, and prints it with the status of
/// the chip.
void probeRead(SstIORegs &regs, volatile std::uint32_t *frameBuffer, std::uint32_t index)
{
  std::uint32_t value = frameBuffer[index];
  std::cout << "    read  [" << index << "] " << hex(value) << ", status " << hex(regs.status)
            << '\n';
}

/// @brief Writes a word of the frame buffer, and prints the status of the chip
/// right after and 1 ms later.
void probeWrite(SstIORegs &regs, volatile std::uint32_t *frameBuffer, std::uint32_t index,
                std::uint32_t value)
{
  frameBuffer[index] = value;
  std::uint32_t status = regs.status;
  usleep(1000);
  std::cout << "    write [" << index << "] " << hex(value) << ", status " << hex(status)
            << ", 1 ms later " << hex(regs.status) << '\n';
}

/// @brief Waits until the chip is idle, at most about a second.
void waitForIdle(SstIORegs &regs)
{
  for (int poll = 0; poll < 1000000 && (regs.status & SST_BUSY); poll++) {
  }
}

/// @brief 16 bit writes and reads, like the pixels of Glide's LFB accesses.
void probeHalfWords(SstIORegs &regs, volatile std::uint32_t *frameBuffer)
{
  auto *halfWords = reinterpret_cast<volatile std::uint16_t *>(frameBuffer);
  std::cout << "  16 bit accesses\n";
  halfWords[0] = 0x1234;
  waitForIdle(regs);
  halfWords[1] = 0x5678;
  waitForIdle(regs);
  std::uint32_t low = halfWords[0];
  std::uint32_t high = halfWords[1];
  std::cout << "    read 16 bit " << hex(low) << ' ' << hex(high) << ", 32 bit "
            << hex(frameBuffer[0]) << ", expected 0x00001234 0x00005678, 0x56781234\n";
}

/**
 * @brief Bursts of accesses without pacing, checked with paced accesses.
 *
 * The words are behind the first two of the single accesses.
 */
void probeBursts(SstIORegs &regs, volatile std::uint32_t *frameBuffer)
{
  constexpr std::uint32_t kFirst = 16;
  constexpr std::uint32_t kWords = 4096;
  PacedFrameBuffer paced(regs, frameBuffer);
  if (regs.status & SST_BUSY) {
    std::cout << "  no bursts, the chip is busy\n";
    return;
  }

  std::cout << "  " << kWords << " writes without pacing" << std::flush;
  for (std::uint32_t i = 0; i < kWords && !interrupted; i++)
    frameBuffer[kFirst + i] = 0xa5000000 | i;
  waitForIdle(regs);
  std::uint32_t errors = 0;
  for (std::uint32_t i = 0; i < kWords && !interrupted; i++)
    errors += paced.read(kFirst + i) != (0xa5000000 | i);
  std::cout << ": " << errors << " words wrong\n";

  std::cout << "  " << kWords << " writes with pacing" << std::flush;
  for (std::uint32_t i = 0; i < kWords && !interrupted; i++)
    paced.write(kFirst + i, 0x5a000000 | i);
  errors = 0;
  for (std::uint32_t i = 0; i < kWords && !interrupted; i++)
    errors += paced.read(kFirst + i) != (0x5a000000 | i);
  std::cout << ": " << errors << " words wrong\n";

  std::cout << "  " << kWords << " reads without pacing" << std::flush;
  waitForIdle(regs);
  errors = 0;
  for (std::uint32_t i = 0; i < kWords && !interrupted; i++)
    errors += frameBuffer[kFirst + i] != (0x5a000000 | i);
  std::cout << ": " << errors << " words wrong, status " << hex(regs.status) << '\n';
}

/**
 * @brief Makes a few single accesses to the frame buffer.
 *
 * The status register has the free entries of the PCI FIFO in bits 0-4, and
 * the busy bits of the chip in bits 5-9. The accesses are repeated without
 * the PCI retry interval of pciInit0.
 */
void probe(SstIORegs &regs, volatile std::uint32_t *frameBuffer)
{
  for (int round = 0; round < 2; round++) {
    if (round == 1)
      regs.pciInit0 = regs.pciInit0 & ~SST_PCI_RETRY_INTERVAL;
    std::cout << "  pciInit0 " << hex(regs.pciInit0) << ", status " << hex(regs.status) << '\n';
    probeRead(regs, frameBuffer, 0);
    probeRead(regs, frameBuffer, 0);
    probeWrite(regs, frameBuffer, 0, round ? 0x13579bdf : 0x12345678);
    probeRead(regs, frameBuffer, 0);
    probeWrite(regs, frameBuffer, 1, round ? 0x02468ace : 0x9abcdef0);
    probeRead(regs, frameBuffer, 1);
    probeRead(regs, frameBuffer, 0);
    if (interrupted)
      return;
  }
  probeHalfWords(regs, frameBuffer);
  probeBursts(regs, frameBuffer);
}

} // namespace

int main(int argc, char **argv)
{
  std::optional<Options> options = parseOptions(argc, argv);
  if (!options || options->help) {
    printUsage(argv[0]);
    return options ? kExitPassed : kExitError;
  }

  std::optional<Card> card = Card::find(options->device);
  if (!card) {
    std::cerr << "No Voodoo3/4/5 found" << (options->device ? " at " + *options->device : "")
              << '\n';
    return kExitError;
  }

  std::string driver = card->driver();
  bool driverUsesFrameBuffer =
      std::find(kFrameBufferDrivers.begin(), kFrameBufferDrivers.end(), driver) !=
      kFrameBufferDrivers.end();
  if (driverUsesFrameBuffer && !options->force) {
    std::cerr << "The " << driver << " driver uses the frame buffer of the card. Unload it, "
              << "or use --force.\n";
    return kExitError;
  }

  if (!card->map())
    return kExitError;
  SstIORegs &regs = card->regs();

  std::cout << "Card:        " << card->name() << ", device " << hex(card->deviceId())
            << (driver.empty() ? "" : ", driver " + driver) << '\n';
  if (regs.dramInit0 == 0xffffffff) {
    std::cerr << "The card does not respond.\n";
    return kExitError;
  }
  if (options->info) {
    printInfo(*card);
    return kExitPassed;
  }
  if (options->dump) {
    auto [offset, bytes] = *options->dump;
    if (offset + bytes > card->frameBufferSize()) {
      std::cerr << "The dump is outside of the frame buffer.\n";
      return kExitError;
    }
    for (std::uint32_t at = offset & ~3u; at < offset + bytes; at += sizeof(std::uint32_t))
      std::cout << hex(at) << ": " << hex(card->frameBuffer()[at / sizeof(std::uint32_t)]) << '\n';
    return kExitPassed;
  }
  if (options->boot)
    printBootResult(card->boot());
  // Like Glide: without the wait states, the bus can be too fast for the
  // chip, which then loses writes and returns wrong reads.
  regs.pciInit0 = regs.pciInit0 | SST_PCI_READ_WS | SST_PCI_WRITE_WS;
  std::cout << "pciInit0:    " << hex(regs.pciInit0) << '\n'
            << "miscInit1:   " << hex(regs.miscInit1) << '\n'
            << "dramInit0:   " << hex(regs.dramInit0) << '\n'
            << "dramInit1:   " << hex(regs.dramInit1) << '\n'
            << "strapInfo:   " << hex(regs.strapInfo) << '\n'
            << "vgaInit0:    " << hex(regs.vgaInit0) << '\n'
            << "pllCtrl2:    " << hex(regs.pllCtrl2) << ", " << hwcBiosPllToKHz(regs.pllCtrl2)
            << " kHz\n"
            << "Memory:      " << (regs.dramInit1 & SST_MCTL_TYPE_SDRAM ? "SDRAM" : "SGRAM")
            << ", " << hwcBiosPllToKHz(regs.pllCtrl1) << " kHz\n";

  std::uint32_t size = card->memorySize();
  if (size == 0) {
    std::cerr << "The memory of the card is not set up.\n";
    return kExitError;
  }
  size = static_cast<std::uint32_t>(std::min<std::size_t>(size, card->frameBufferSize()));
  std::cout << "Memory size: " << (size >> 20) << " MB\n"
            << "status:      " << hex(regs.status) << "\n\n";
  if (regs.status & SST_BUSY)
    std::cout << "The chip is busy, e.g. with the commands of a Glide program that was "
                 "killed. The accesses are not paced then; power the card off to reset it.\n\n";

  std::signal(SIGINT, onInterrupt);
  std::signal(SIGTERM, onInterrupt);

  if (options->probe) {
    LinearFrameBuffer linear(regs, card->isNapalm());
    probe(regs, card->frameBuffer());
    return kExitPassed;
  }

  std::uint32_t failed = 0;
  {
    LinearFrameBuffer linear(regs, card->isNapalm());
    PacedFrameBuffer frameBuffer(regs, card->frameBuffer());
    SavedContent saved(frameBuffer, size);
    FrameBufferMemory memory(frameBuffer, size);
    failed = runTests(memory, *options);
  }

  if (interrupted) {
    std::cout << "\nInterrupted\n";
    return kExitError;
  }
  std::cout << '\n' << (failed ? "FAILED" : "PASSED") << '\n';
  return failed ? kExitFailed : kExitPassed;
}
