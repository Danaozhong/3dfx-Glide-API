#include <sstream>

#include "card.h"
#include <fxpci.h>

namespace {

constexpr FxU32 kAnyDeviceId = 0xFFFFU;
constexpr FxU32 kBaseAddressBitmask = 0x03U;

} // namespace

Mapping::~Mapping()
{
  if (addr_ != nullptr) {
    pciUnmapPhysical(reinterpret_cast<unsigned long>(addr_), size_);
  }
}

std::optional<Card> Card::find(const std::optional<std::string> &name)
{
  (void)name;
  if (!pciOpen()) {
    return std::nullopt;
  }

  FxU32 cardNumber = 0;
  while (true) {
    // Match the first 3dfx card we find.
    FxU32 deviceNum = 0;
    if (!pciFindCardMulti(kVendor3dfx, kAnyDeviceId, &deviceNum, cardNumber)) {
      return std::nullopt;
    }

    // Get the device ID & return the found card.
    FxU32 devId = 0;
    if (!pciGetConfigData(PCI_DEVICE_ID, deviceNum, &devId)) {
      return std::nullopt;
    }

    // Check if the device is supported.
    if (!isSupported(devId)) {
      cardNumber++;
      continue;
    }
    return Card(deviceNum, devId);
  }
}

std::string Card::name() const
{
  std::ostringstream ss;
  ss << "device: " << deviceId_ << ", number: " << std::hex << deviceNumber_ << std::dec;
  return ss.str();
}

/// @return The kernel driver of the card, empty if no driver is bound.
std::string Card::driver() const
{
  return "";
}

bool Card::checkPreconditions() const
{
  return true;
}

bool Card::map()
{
  // Map BAR0 (MMIO) and BAR1 (LFB)
  for (FxU32 bAddr = 0; bAddr < 2; bAddr++) {
    // Probe the length of the BAR
    FxU32 temp = 0xFFFFFFFF;
    FxU32 sizeMask = 0;
    FxU32 save = 0;

    auto reg = PCI_BASE_ADDRESS_0;
    if (bAddr == 1) {
      reg = PCI_BASE_ADDRESS_1;
    }

    // Backup what is currently there.
    pciGetConfigData(reg, deviceNumber_, &save);

    // Fill with 0xFF.
    pciSetConfigData(reg, deviceNumber_, &temp);

    // Check what actually was written - gives us the size.
    pciGetConfigData(reg, deviceNumber_, &sizeMask);

    // Restore with the backup.
    pciSetConfigData(reg, deviceNumber_, &save);

    // Decode the mask length into the length.
    // This is done by removing (masking) the lower 4 flag bits,
    // then inverting, and adding 1.
    // E.g. 0xFFFF0003 -> 0xFFFF0000 -> 0x0000FFFF -> 0x00010000 -> 0x10000
    FxU32 barSize = ~(sizeMask & ~0x0FU) + 1U;

    unsigned long virtualAddress = 0;
    if (!pciMapPhysicalDeviceToLinear(&virtualAddress, (deviceNumber_ >> 5) & 0xFF,
                                      save & ~0x0FU, &barSize)) {
      virtualAddress = 0;
    }

    if (virtualAddress == 0) {
      // In an error case, unmap whatever is mapped.
      frameBuffer_ = std::nullopt;
      io_ = std::nullopt;
      return false;
    }

    if (bAddr == 0) {
      io_.emplace(reinterpret_cast<void *>(virtualAddress), barSize);
    } else {
      frameBuffer_.emplace(reinterpret_cast<void *>(virtualAddress), barSize);
    }
  }

  return true;
}

hwcBootResult Card::boot() const
{
  // On DOS, the card was already booted by the BIOS
  return HWC_BOOT_NOT_NEEDED;
}

/// @return The configuration table of the BIOS, no value if the ROM has none.
std::optional<hwcBiosCfg> Card::biosCfg() const
{
  // Not implemented
  return std::nullopt;
}
