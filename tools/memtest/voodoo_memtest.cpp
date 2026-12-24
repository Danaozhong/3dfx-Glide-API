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
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <unistd.h>

#include <3dfx.h>
#include <h3defs.h>
#include <h3regs.h>

#include "card.h"
#include "memtest.h"

namespace {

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
  Options options;
  auto nextArg = [&](int &i) -> const char * {
    return (i + 1 < argc) ? argv[++i] : nullptr;
  };

  for (int i = 1; i < argc; ++i) {
    std::string_view arg = argv[i];
    if (arg == "-d" || arg == "--device") {
      const char *val = nextArg(i);
      if (!val) return std::nullopt;
      options.device = val;
    } else if (arg == "-n" || arg == "--passes") {
      const char *val = nextArg(i);
      if (!val) return std::nullopt;
      options.passes = static_cast<std::uint32_t>(std::strtoul(val, nullptr, 0));
    } else if (arg == "-s" || arg == "--seed") {
      const char *val = nextArg(i);
      if (!val) return std::nullopt;
      options.seed = static_cast<std::uint32_t>(std::strtoul(val, nullptr, 0));
    } else if (arg == "-f" || arg == "--force") {
      options.force = true;
    } else if (arg == "-b" || arg == "--no-boot") {
      options.boot = false;
    } else if (arg == "-i" || arg == "--info") {
      options.info = true;
    } else if (arg == "-p" || arg == "--probe") {
      options.probe = true;
    } else if (arg == "-k" || arg == "--keep-going") {
      options.keepGoing = true;
    } else if (arg == "-D" || arg == "--dump") {
      const char *val = nextArg(i);
      if (!val) return std::nullopt;
      char *end = nullptr;
      auto offset = static_cast<std::uint32_t>(std::strtoul(val, &end, 0));
      if (*end != ':') return std::nullopt;
      auto bytes = static_cast<std::uint32_t>(std::strtoul(end + 1, nullptr, 0));
      options.dump = std::make_pair(offset, bytes);
    } else if (arg == "-h" || arg == "--help") {
      options.help = true;
    } else {
      return std::nullopt;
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
            << hex(fifo.holeCount) << std::endl;
  if (readPtr == 0)
    return;

  std::uint32_t index = readPtr / sizeof(std::uint32_t);
  std::uint32_t first = index > kWordsAround ? index - kWordsAround : 0;
  std::uint32_t end = index + kWordsAround;
  if (end > card.frameBufferSize() / sizeof(std::uint32_t))
    return;
  for (std::uint32_t word = first; word < end; word++)
    std::cout << (word == index ? "  > " : "    ") << hex(word * sizeof(std::uint32_t)) << ": "
              << hex(card.frameBuffer()[word]) << std::endl;
}

/// @brief Prints the registers of the card and the table of its BIOS.
void printInfo(const Card &card)
{
  SstIORegs &regs = card.regs();
  std::cout << "status:      " << hex(regs.status) << std::endl
            << "pciInit0:    " << hex(regs.pciInit0) << std::endl
            << "vgaInit0:    " << hex(regs.vgaInit0) << std::endl
            << "vgaInit1:    " << hex(regs.vgaInit1) << std::endl
            << "miscInit0:   " << hex(regs.miscInit0) << std::endl
            << "miscInit1:   " << hex(regs.miscInit1) << std::endl
            << "dramInit0:   " << hex(regs.dramInit0) << std::endl
            << "dramInit1:   " << hex(regs.dramInit1) << std::endl
            << "strapInfo:   " << hex(regs.strapInfo) << std::endl
            << "pllCtrl0:    " << hex(regs.pllCtrl0) << ", " << hwcBiosPllToKHz(regs.pllCtrl0)
            << " kHz\n"
            << "pllCtrl1:    " << hex(regs.pllCtrl1) << ", " << hwcBiosPllToKHz(regs.pllCtrl1)
            << " kHz\n"
            << "pllCtrl2:    " << hex(regs.pllCtrl2) << std::endl
            << "Memory size: " << (card.memorySize() >> 20) << " MiB, aperture "
            << (card.frameBufferSize() >> 20) << " MiB\n"
            << "lfbMemoryConfig: " << hex(regs.lfbMemoryConfig) << std::endl;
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
            << ", sgramMode " << hex(cfg->sgramMode) << std::endl
            << "             miscInit0 " << hex(cfg->miscInit0) << ", miscInit1 "
            << hex(cfg->miscInit1) << ", pciInit0 " << hex(cfg->pciInit0) << std::endl
            << "BIOS ran:    " << (hwcBootNeeded(&regs, &*cfg) ? "no" : "yes") << std::endl;
}

void printResult(const memtest::Result &result)
{
  std::cout << "    " << result.errorCount << " errors at " << hex(result.firstOffset) << " to "
            << hex(result.lastOffset) << std::endl;
  for (const auto &error : result.reported)
    std::cout << "    " << hex(error.offset) << ": wrote " << hex(error.expected) << ", read "
              << hex(error.actual) << std::endl;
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
      std::cout << "Pass " << pass + 1 << " of " << options.passes << std::endl;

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
            << std::endl;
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
            << ", 1 ms later " << hex(regs.status) << std::endl;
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
  std::cout << ": " << errors << " words wrong, status " << hex(regs.status) << std::endl;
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
    std::cout << "  pciInit0 " << hex(regs.pciInit0) << ", status " << hex(regs.status) << std::endl;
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
              << std::endl;
    return kExitError;
  }


  if (!card->checkPreconditions() && !options->force) {
    return kExitError;
  }

  if (!card->map()) {
    return kExitError;
  }
  SstIORegs &regs = card->regs();
  const auto driver = card->driver();
  std::cout << "Card:        " << card->name() << ", device " << hex(card->deviceId())
            << (driver.empty() ? "" : ", driver " + driver) << std::endl;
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
      std::cout << hex(at) << ": " << hex(card->frameBuffer()[at / sizeof(std::uint32_t)]) << std::endl;
    return kExitPassed;
  }
  if (options->boot)
    printBootResult(card->boot());
  // Like Glide: without the wait states, the bus can be too fast for the
  // chip, which then loses writes and returns wrong reads.
  regs.pciInit0 = regs.pciInit0 | SST_PCI_READ_WS | SST_PCI_WRITE_WS;
  std::cout << "pciInit0:    " << hex(regs.pciInit0) << std::endl
            << "miscInit1:   " << hex(regs.miscInit1) << std::endl
            << "dramInit0:   " << hex(regs.dramInit0) << std::endl
            << "dramInit1:   " << hex(regs.dramInit1) << std::endl
            << "strapInfo:   " << hex(regs.strapInfo) << std::endl
            << "vgaInit0:    " << hex(regs.vgaInit0) << std::endl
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
  std::cout << "Memory size: " << (size >> 20) << " MiB\n"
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
  std::cout << std::endl << (failed ? "FAILED" : "PASSED") << std::endl;
  return failed ? kExitFailed : kExitPassed;
}
