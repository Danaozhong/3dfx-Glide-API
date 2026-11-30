/*
** voodoo_memtest.c - tests the frame buffer memory of a Voodoo3/4/5 (Linux)
**
** The card is accessed through sysfs, which needs root rights, but neither
** Glide nor a kernel driver. The memory has to be set up already, by the
** video BIOS, or by Glide booting the card (hwcBootFromBios). The test
** changes the memory, its content is saved before and restored after.
**
** On a Voodoo5 5500, only the memory of the first chip is tested.
*/
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <3dfx.h>
#include <h3regs.h>
#include <h3defs.h>

#include "hwcbios.h"
#include "memtest.h"

#define SYSFS_PCI_DEVICES "/sys/bus/pci/devices"

/* Size of the path of a device directory, e.g.
 * "/sys/bus/pci/devices/0000:01:00.0" has 34 characters. */
#define SYSFS_DIR_SIZE 512
/* Size of the path of a file in a device directory */
#define SYSFS_PATH_SIZE (SYSFS_DIR_SIZE + 88)
/* Size of the first line of a sysfs file */
#define SYSFS_LINE_SIZE 128

#define PCI_VENDOR_3DFX 0x121a

/* PCI device IDs of the chips with this memory controller */
#define PCI_DEVICE_BANSHEE     0x0003
#define PCI_DEVICE_NAPALM_MIN  0x0006
#define PCI_DEVICE_NAPALM_MAX  0x000f

/* Kernel drivers that use the frame buffer themselves. The 3dfx driver of
 * Device3Dfx only maps the card for Glide. */
static const char *const fbDrivers[] = { "tdfxfb", "tdfx" };

/* Exit codes */
#define EXIT_PASSED 0
#define EXIT_FAILED 1
#define EXIT_ERROR  2

#define IO_REG(io, reg) ((io)[offsetof(SstIORegs, reg) / 4])

typedef struct {
  char dir[SYSFS_DIR_SIZE];
  FxU32 deviceID;
  volatile FxU32 *io;
  size_t ioSize;
  volatile FxU32 *fb;
  size_t fbSize;
} card;

static volatile sig_atomic_t interrupted;

static void
onInterrupt(int sig)
{
  (void)sig;
  interrupted = 1;
}

/**
 * @brief Reads the first line of a sysfs file.
 * @param[in] dir The device directory.
 * @param[in] name The file in @p dir.
 * @param[out] line The line.
 * @return FXFALSE if the file can not be read.
 */
static FxBool
readSysfsLine(const char *dir, const char *name, char line[SYSFS_LINE_SIZE])
{
  char path[SYSFS_PATH_SIZE] = { 0 };
  FILE *f = NULL;
  FxBool ok = FXFALSE;

  snprintf(path, sizeof(path), "%s/%s", dir, name);
  f = fopen(path, "r");
  if (!f)
    return FXFALSE;
  ok = fgets(line, SYSFS_LINE_SIZE, f) != NULL;
  fclose(f);
  return ok;
}

static FxBool
readSysfsHex(const char *dir, const char *name, FxU32 *value)
{
  char line[SYSFS_LINE_SIZE] = { 0 };

  if (!readSysfsLine(dir, name, line))
    return FXFALSE;
  *value = (FxU32)strtoul(line, NULL, 16);
  return FXTRUE;
}

static FxBool
isSupported(FxU32 deviceID)
{
  return deviceID >= PCI_DEVICE_BANSHEE && deviceID <= PCI_DEVICE_NAPALM_MAX;
}

static FxBool
isNapalm(FxU32 deviceID)
{
  return deviceID >= PCI_DEVICE_NAPALM_MIN && deviceID <= PCI_DEVICE_NAPALM_MAX;
}

/**
 * @brief Finds the card.
 * @param[in] name The PCI address, e.g. 0000:01:00.0, NULL for the first card.
 * @param[out] c The sysfs directory and the device ID of the card.
 * @return FXFALSE if there is no such card.
 */
static FxBool
findCard(const char *name, card *c)
{
  DIR *devices = opendir(SYSFS_PCI_DEVICES);
  struct dirent *entry = NULL;
  FxBool found = FXFALSE;

  if (!devices) {
    perror(SYSFS_PCI_DEVICES);
    return FXFALSE;
  }

  /* Checks the PCI devices one by one, for the first function of a supported
   * 3dfx chip; the second chip of a Voodoo5 is function 1. */
  while (!found && (entry = readdir(devices)) != NULL) {
    FxU32 vendor = 0;
    size_t len = strlen(entry->d_name);

    if (entry->d_name[0] == '.')
      continue;
    if (name ? strcmp(entry->d_name, name) != 0
             : len < 2 || strcmp(entry->d_name + len - 2, ".0") != 0)
      continue;
    snprintf(c->dir, sizeof(c->dir), "%s/%s", SYSFS_PCI_DEVICES, entry->d_name);
    found = readSysfsHex(c->dir, "vendor", &vendor) && vendor == PCI_VENDOR_3DFX &&
            readSysfsHex(c->dir, "device", &c->deviceID) && isSupported(c->deviceID);
  }
  closedir(devices);
  return found;
}

/**
 * @brief Name of the kernel driver of the card.
 * @param[in] c The card.
 * @param[out] driver The name, empty if no driver is bound.
 * @param[in] size Size of @p driver.
 */
static void
getDriver(const card *c, char *driver, size_t size)
{
  char path[SYSFS_PATH_SIZE] = { 0 };
  char link[SYSFS_PATH_SIZE] = { 0 };
  const char *slash = NULL;
  ssize_t len = 0;

  driver[0] = '\0';
  snprintf(path, sizeof(path), "%s/driver", c->dir);
  len = readlink(path, link, sizeof(link) - 1);
  if (len <= 0)
    return;
  link[len] = '\0';
  slash = strrchr(link, '/');
  snprintf(driver, size, "%s", slash ? slash + 1 : link);
}

/**
 * @brief Maps a BAR of the card.
 * @param[in] c The card.
 * @param[in] bar The BAR.
 * @param[out] size Size of the BAR in bytes.
 * @return The mapping, NULL on failure.
 */
static volatile FxU32 *
mapBar(const card *c, int bar, size_t *size)
{
  char path[SYSFS_PATH_SIZE] = { 0 };
  struct stat st;
  void *map = MAP_FAILED;
  int fd = -1;

  snprintf(path, sizeof(path), "%s/resource%d", c->dir, bar);
  fd = open(path, O_RDWR | O_SYNC);
  if (fd < 0) {
    fprintf(stderr, "%s: %s\n", path, strerror(errno));
    return NULL;
  }
  if (fstat(fd, &st) == 0 && st.st_size > 0) {
    *size = (size_t)st.st_size;
    map = mmap(NULL, *size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  }
  close(fd);
  if (map == MAP_FAILED) {
    fprintf(stderr, "%s: can not map: %s\n", path, strerror(errno));
    return NULL;
  }
  return (volatile FxU32 *)map;
}

/* Enables the memory decoding of a card that the firmware left disabled. */
static void
enableCard(const card *c)
{
  char path[SYSFS_PATH_SIZE] = { 0 };
  FxU32 enabled = 1;
  FILE *f = NULL;

  if (!readSysfsHex(c->dir, "enable", &enabled) || enabled)
    return;
  snprintf(path, sizeof(path), "%s/enable", c->dir);
  f = fopen(path, "w");
  if (f) {
    fputs("1", f);
    fclose(f);
  }
}

/**
 * @brief Memory size per chip, from the strapping of the memory controller.
 * @param[in] c The card.
 * @return The size in bytes, 0 if the memory is not set up.
 */
static FxU32
memorySize(const card *c)
{
  FxU32 dramInit0 = IO_REG(c->io, dramInit0);
  FxU32 dramInit1 = IO_REG(c->io, dramInit1);
  FxU32 chips = (dramInit0 & SST_SGRAM_NUM_CHIPSETS) ? 8 : 4;
  FxU32 mbits = 0;

  if (isNapalm(c->deviceID)) {
    switch (dramInit0 & SST_H5_SGRAM_TYPE) {
    case SST_SGRAM_TYPE_8MBIT:   mbits = 8;   break;
    case SST_SGRAM_TYPE_16MBIT:  mbits = 16;  break;
    case SST_SGRAM_TYPE_32MBIT:  mbits = 32;  break;
    case SST_SGRAM_TYPE_64MBIT:  mbits = 64;  break;
    case SST_SGRAM_TYPE_128MBIT: mbits = 128; break;
    default: return 0;
    }
  } else if (dramInit1 & SST_MCTL_TYPE_SDRAM) {
    chips = 8;
    mbits = 16;
  } else {
    switch (dramInit0 & SST_SGRAM_TYPE) {
    case SST_SGRAM_TYPE_8MBIT:  mbits = 8;  break;
    case SST_SGRAM_TYPE_16MBIT: mbits = 16; break;
    default: return 0;
    }
  }
  return chips * mbits / 8 << 20;
}

static FxU32
readWord(void *ctx, FxU32 offset)
{
  return ((volatile FxU32 *)ctx)[offset / 4];
}

static void
writeWord(void *ctx, FxU32 offset, FxU32 value)
{
  ((volatile FxU32 *)ctx)[offset / 4] = value;
}

static void
printResult(const memtestResult *result)
{
  FxU32 i;

  printf("    %u errors at 0x%08x to 0x%08x\n", result->errorCount,
         result->firstOffset, result->lastOffset);
  for (i = 0; i < result->reportedCount; i++)
    printf("    0x%08x: wrote 0x%08x, read 0x%08x\n", result->reported[i].offset,
           result->reported[i].expected, result->reported[i].actual);
  for (i = 0; i < MEMTEST_BUS_WORDS; i++)
    if (result->dataBits[i])
      printf("    data lines %3u-%3u: 0x%08x failed\n", i * 32, i * 32 + 31,
             result->dataBits[i]);
  if (result->addressBits)
    printf("    address bits: 0x%08x failed\n", result->addressBits);
}

static void
usage(const char *program)
{
  printf("Usage: %s [options]\n"
         "Tests the frame buffer memory of a Voodoo3/4/5. Needs root rights.\n"
         "\n"
         "  -d, --device <pci address>  the card, e.g. 0000:01:00.0, default is the first\n"
         "  -n, --passes <n>            repeats the tests, default 1\n"
         "  -s, --seed <n>              seed of the random pattern, default 1, changes per pass\n"
         "  -f, --force                 runs even if a frame buffer driver uses the card\n"
         "  -h, --help                  this help\n"
         "\n"
         "Exit code 0 if the memory passed, 1 if it failed, 2 on other errors.\n",
         program);
}

int
main(int argc, char **argv)
{
  static const struct option options[] = {
    { "device", required_argument, NULL, 'd' },
    { "passes", required_argument, NULL, 'n' },
    { "seed", required_argument, NULL, 's' },
    { "force", no_argument, NULL, 'f' },
    { "help", no_argument, NULL, 'h' },
    { NULL, 0, NULL, 0 }
  };
  const char *device = NULL;
  FxU32 passes = 1, seed = 1, pass = 0, i = 0, size = 0, failed = 0;
  FxU32 lfbMemoryConfig = 0, linearConfig = 0, stepCount = 0;
  FxBool force = FXFALSE;
  memtestStep steps[MEMTEST_DEFAULT_STEPS];
  memtestMemory mem;
  char driver[64] = { 0 };
  FxU32 *saved = NULL;
  card c;
  int opt = 0;

  memset(&c, 0, sizeof(c));
  while ((opt = getopt_long(argc, argv, "d:n:s:fh", options, NULL)) != -1) {
    switch (opt) {
    case 'd': device = optarg; break;
    case 'n': passes = (FxU32)strtoul(optarg, NULL, 0); break;
    case 's': seed = (FxU32)strtoul(optarg, NULL, 0); break;
    case 'f': force = FXTRUE; break;
    case 'h': usage(argv[0]); return EXIT_PASSED;
    default: usage(argv[0]); return EXIT_ERROR;
    }
  }

  if (!findCard(device, &c)) {
    fprintf(stderr, "No Voodoo3/4/5 found%s%s\n", device ? " at " : "",
            device ? device : "");
    return EXIT_ERROR;
  }

  getDriver(&c, driver, sizeof(driver));
  for (i = 0; i < sizeof(fbDrivers) / sizeof(fbDrivers[0]); i++) {
    if (strcmp(driver, fbDrivers[i]) == 0 && !force) {
      fprintf(stderr, "The %s driver uses the frame buffer of the card. Unload it, "
              "or use --force.\n", driver);
      return EXIT_ERROR;
    }
  }

  enableCard(&c);
  c.io = mapBar(&c, 0, &c.ioSize);
  c.fb = mapBar(&c, 1, &c.fbSize);
  if (!c.io || !c.fb || c.ioSize < sizeof(SstIORegs))
    return EXIT_ERROR;

  printf("Card:        %s, device 0x%04x%s%s\n", strrchr(c.dir, '/') + 1, c.deviceID,
         driver[0] ? ", driver " : "", driver);
  if (IO_REG(c.io, dramInit0) == 0xffffffff) {
    fprintf(stderr, "The card does not respond.\n");
    return EXIT_ERROR;
  }
  printf("dramInit0:   0x%08x\n", IO_REG(c.io, dramInit0));
  printf("dramInit1:   0x%08x\n", IO_REG(c.io, dramInit1));
  printf("strapInfo:   0x%08x\n", IO_REG(c.io, strapInfo));
  printf("Memory:      %s, %u kHz\n",
         IO_REG(c.io, dramInit1) & SST_MCTL_TYPE_SDRAM ? "SDRAM" : "SGRAM",
         hwcBiosPllToKHz(IO_REG(c.io, pllCtrl1)));

  size = memorySize(&c);
  if (size == 0) {
    fprintf(stderr, "The memory of the card is not set up. Boot it with its "
            "BIOS, or by starting a Glide program.\n");
    return EXIT_ERROR;
  }
  if (size > c.fbSize)
    size = (FxU32)c.fbSize;
  printf("Memory size: %u MB\n\n", size >> 20);

  saved = malloc(size);
  if (!saved) {
    fprintf(stderr, "Out of memory\n");
    return EXIT_ERROR;
  }

  /* With the tiled region beginning at the last page, the whole frame
   * buffer aperture is linear. */
  lfbMemoryConfig = IO_REG(c.io, lfbMemoryConfig);
  linearConfig = isNapalm(c.deviceID) ? SST_RAW_LFB_TILE_BEGIN_PAGE
                                      : (SST_RAW_LFB_TILE_BEGIN_PAGE & 0x1fff);
  IO_REG(c.io, lfbMemoryConfig) = linearConfig;
  for (i = 0; i < size / 4; i++)
    saved[i] = c.fb[i];

  signal(SIGINT, onInterrupt);
  signal(SIGTERM, onInterrupt);

  mem.size = size;
  mem.read = readWord;
  mem.write = writeWord;
  mem.ctx = (void *)c.fb;

  for (pass = 0; pass < passes && !interrupted; pass++) {
    if (passes > 1)
      printf("Pass %u of %u\n", pass + 1, passes);
    stepCount = memtestDefaultSteps(seed + pass, steps);
    for (i = 0; i < stepCount && !interrupted; i++) {
      memtestResult result;

      printf("  %-22s ", steps[i].name);
      fflush(stdout);
      memtestClear(&result);
      if (memtestRun(&mem, &steps[i], &result)) {
        printf("passed\n");
      } else {
        printf("FAILED\n");
        printResult(&result);
        failed++;
      }
    }
  }

  for (i = 0; i < size / 4; i++)
    c.fb[i] = saved[i];
  IO_REG(c.io, lfbMemoryConfig) = lfbMemoryConfig;
  free(saved);

  if (interrupted) {
    printf("\nInterrupted\n");
    return EXIT_ERROR;
  }
  printf("\n%s\n", failed ? "FAILED" : "PASSED");
  return failed ? EXIT_FAILED : EXIT_PASSED;
}
