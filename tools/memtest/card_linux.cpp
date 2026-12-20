#include "card.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "hwcsysfs.h"

namespace {

/// Kernel drivers that use the frame buffer themselves. The 3dfx driver of
/// Device3Dfx only maps the card for Glide.
constexpr std::array<std::string_view, 2> kFrameBufferDrivers{"tdfxfb", "tdfx"};

std::optional<unsigned long long> readSysfsHex(const fs::path &dir, const char *name)
{
  unsigned long long value = 0;
  if (!hwcSysfsReadHex(dir.c_str(), name, &value))
    return std::nullopt;
  return value;
}

/**
 * @brief Maps a sysfs resource file.
 * @param[in] file The file, e.g. /sys/bus/pci/devices/0000:01:00.0/resource1.
 * @return The mapping, no value on failure.
 */
std::optional<Mapping> mapBarToVirtualMemory(const fs::path &file)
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

} // namespace

Mapping::~Mapping()
{
  if (addr_) {
    munmap(addr_, size_);
  }
}

std::optional<Card> Card::find(const std::optional<std::string> &name)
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

std::string Card::name() const
{
  return dir_.filename().string();
}

/// @return The kernel driver of the card, empty if no driver is bound.
std::string Card::driver() const
{
  std::error_code error;
  fs::path link = fs::read_symlink(dir_ / "driver", error);
  return error ? std::string() : link.filename().string();
}

bool Card::checkPreconditions() const
{
  bool driverUsesFrameBuffer =
      std::find(kFrameBufferDrivers.begin(), kFrameBufferDrivers.end(), driver()) !=
      kFrameBufferDrivers.end();
  if (driverUsesFrameBuffer) {
    std::cerr << "The " << driver() << " driver uses the frame buffer of the card. Unload it, "
              << "or use --force.\n";
    return false;
  }
  return true;
}

bool Card::map()
{
  if (!enableMemoryDecoding()) {
    return false;
  }

  // Map BAR0 / MMIO
  io_ = mapBarToVirtualMemory(dir_ / "resource0");

  // Map BAR1 / Local Frame Buffer
  frameBuffer_ = mapBarToVirtualMemory(dir_ / "resource1");
  return io_ && frameBuffer_ && io_->size() >= SST_CMDAGP_OFFSET + sizeof(SstCRegs);
}

hwcBootResult Card::boot() const
{
  return hwcSysfsBoot(dir_.c_str(), &regs(), isNapalm());
}

/// @return The configuration table of the BIOS, no value if the ROM has none.
std::optional<hwcBiosCfg> Card::biosCfg() const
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
 * @brief Sets the memory space bit of the PCI command register.
 *
 * Writes the configuration space directly. It would also be possible
 * enabling the device through sysfs "enable".
 *
 * @return False if the configuration space can not be accessed.
 */
bool Card::enableMemoryDecoding() const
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
