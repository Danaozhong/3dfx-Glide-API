/**
** @file
** @brief Interface of the 3dfx chip simulator (CSIM).
**
** The original simulator was never released. This header declares what the
** Glide sources need to compile with -DHAL_CSIM, and the C++ sources in src/
** implement it with a simulated board: the board address space is plain
** memory, and register reads return what was written. Each chip runs in a
** thread of its own, which executes the command FIFO and the register
** writes in the order the host wrote them; the status register shows the
** chip busy until it has done so. The chip renders triangles (see
** src/chip.h), so Glide can be tested without hardware.
**
** A board can have up to 8 chips, which render with SLI, see
** csimSetChipCount.
**
** Glide sets the simulated boards up through the fxHal* functions of
** fxhal.h and accesses their address space through halLoad32, halStore32
** and friends, which src/csim.cpp implements as well.
**
** Environment variables:
** - CSIM_TRACE: a file name; all writes into board memory are logged there
**   as "W <board> <offset> <value>".
** - CSIM_DUMP: a file name prefix; the swapped images are written to
**   "<CSIM_DUMP><n>.ppm", see src/video.h.
** - CSIM_WINDOW: 0 disables the window that shows the swapped images, see
**   src/display.h.
** - CSIM_REFRESH: a refresh rate in Hz; the video unit scans the swapped
**   images out in real time, and swaps with vsync wait for its vertical
**   retrace, see src/video.h and csimGetScannedFrame.
** - CSIM_SLI_SYNC_SWAP: 0 makes each chip of an SLI board swap on its own,
**   instead of all of them together.
**
*/
#ifndef __CSIM_H__
#define __CSIM_H__

#include <3dfx.h>
#include <h3regs.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The chip simulator state that the Glide API reads or writes. */
typedef struct CsimPrivate_s {
  struct {
    FxU32 chipCount;      /**< Number of chips on the simulated board. */
    FxU32 sliBandHeight;  /**< SLI band height in scanlines.           */
  } environment;
  SstCRegs cmd;           /**< Command FIFO registers of the chip.     */
} CsimPrivate;

/**
** @brief The private state of the chip with the registers @p sst.
**
** The original code kept this pointer in SstRegs.reservedD[1], which is only
** 32 bits wide. A function lookup works for 64-bit builds too.
**
** @param[in] sst The registers of the chip.
** @return NULL if @p sst is not a simulated chip.
*/
CsimPrivate *csimGetPrivate(const volatile void *sst);
/** @brief The private state of the chip with the registers @p sst. */
#define CSIM_PRIVATE(sst) csimGetPrivate(sst)

/**
** @brief Sets the number of chips of each simulated board, before the first
** chip is created.
**
** Chips 0 to @p chipCount - 1 form the first board, the next @p chipCount
** chips the second one, and so on. The first chip of a board is its master:
** writes into its address space go to all chips of the board, like the
** host writes on an SLI board. Each chip has its own memory, and renders
** the scanlines that sliCtrl gives it.
**
** @param[in] chipCount 1, 2, 4 or 8, the values that the log2 chip count
** field of sliCtrl can hold, and at most HAL_MAX_BOARDS.
** @return The number of chips used: @p chipCount, or 1 if it is not one of
** these values or chips exist already.
*/
FxU32 csimSetChipCount(FxU32 chipCount);

/**
** @brief Creates the simulated chip with the given index.
** @param[in] chipIndex Index of the chip.
** @return The registers of the chip or NULL on failure.
*/
volatile SstRegs *csimInit(FxU32 chipIndex);

/**
** @brief Makes the chip appear as a PCI multi-function device (SLI boards).
** @param[in] sst The registers of the chip.
*/
void csimMakeMultiFunctionDevice(volatile SstRegs *sst);

#include <csimstats.h>

#ifdef __cplusplus
}
#endif

#endif /* __CSIM_H__ */
