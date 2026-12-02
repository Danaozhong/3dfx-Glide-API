/**
** @file
** @brief Statistics and checks of the simulated CSIM board for tests.
**
** This header does not depend on the Glide headers, so test programs can
** include it next to glide.h.
*/
#ifndef __CSIMSTATS_H__
#define __CSIMSTATS_H__

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Export of the test functions: the simulated board is linked into the
** Glide DLL, which has to export them. */
#if defined(_WIN32) && defined(CSIM_BUILD)
#define CSIM_API __declspec(dllexport)
#else
#define CSIM_API
#endif

/** @brief Statistics accumulated since the first board was created.
**
** The chips of an SLI board count fastFills, swaps and fifoWraps once for
** the board, fifoErrors and unsimulated for each chip. */
typedef struct CsimStats_s {
  unsigned int boardsMapped;    /**< Boards created by csimInit/fxHalMapBoard.  */
  unsigned int fifoInits;       /**< Calls to fxHalInitCmdFifo.                 */
  unsigned int fifoWords;       /**< 32-bit words written into a command FIFO. */
  unsigned int fifoWraps;       /**< Jump packets executed by the FIFO.         */
  unsigned int fifoErrors;      /**< Illegal packets, or words out of order.   */
  unsigned int regWrites;       /**< Other writes into a board address space.  */
  unsigned int regReads;        /**< Reads from a board address space.         */
  unsigned int foreignAccesses; /**< HAL accesses outside of all boards.       */
  unsigned int fastFills;       /**< fastfillCMD executed (buffer clears).     */
  unsigned int swaps;           /**< swapbufferCMD executed.                   */
  unsigned int unsimulated;     /**< Commands and pixels needing features the
                                     chip does not simulate, e.g. fog.        */
} CsimStats;

/**
** @brief Copies the statistics accumulated since the first board was created,
** after the chips executed all commands.
** @param[out] stats Receives the statistics. Ignored if NULL.
*/
CSIM_API void csimGetStats(CsimStats *stats);

/**
** @brief The image shown by the last swap of a board, top row first.
**
** Pixels are 0xAARRGGBB, with 5 and 6 bit channels expanded to 8 bits.
*/
typedef struct CsimImage_s {
  unsigned int width;
  unsigned int height;
  const unsigned int *pixels; /**< Not owned. Valid until the next swap of the board. */
} CsimImage;

/**
** @brief Gets the image shown by the last swap of @p board, after the chips
** executed all commands.
**
** @p board is the index of a chip, see csimSetChipCount. For the master
** chip of an SLI board, the image is the one of the board: each scanline
** comes from the chip that rendered it, at the same swap. For the other
** chips, it holds only the scanlines of the chip, the others are black.
**
** @param[in] board Index of the board.
** @param[out] image Receives the image.
** @return Nonzero, with @p image filled, if the board has swapped at least once.
*/
CSIM_API int csimGetSwappedImage(unsigned int board, CsimImage *image);

/**
** @brief A frame that the video unit of a board scanned out, see
** CSIM_REFRESH in csim.h.
**
** Each line comes from the image of the last swap of a chip at the time the
** beam was on it. Without vsync, the chips of an SLI board swap at slightly
** different times, so lines next to each other can show different frames.
*/
typedef struct CsimScannedFrame_s {
  unsigned int number; /**< Frames scanned out before this one. */
  unsigned int width;
  unsigned int height;
  const unsigned int *pixels;    /**< 0xAARRGGBB, top row first.                    */
  const unsigned int *lineSwaps; /**< For each line, swaps of its chip up to the one
                                      that showed it; 0 if it had not swapped.      */
  const unsigned int *lineChips; /**< For each line, the chip it came from.         */
} CsimScannedFrame;

/**
** @brief Copies the last frame that the video unit of @p board scanned out.
** @param[in] board Index of the master chip of the board.
** @param[out] frame Receives the frame. It points to memory of the
** simulator, valid until the next call.
** @return Nonzero, with @p frame filled, if CSIM_REFRESH is set and the beam
** finished a frame.
*/
CSIM_API int csimGetScannedFrame(unsigned int board, CsimScannedFrame *frame);

/**
** @brief Whether the window that shows the swapped images is open.
**
** It opens at the first swap, if the build has a window and CSIM_WINDOW is
** not 0, and stays open until the user closes it.
** @return Nonzero while it is open.
*/
CSIM_API int csimWindowIsOpen(void);

/**
** @brief Checks that the @p size bytes at @p p are memory of a board, e.g. a
** pointer that Glide hands out to the application.
** @param[in] p The start of the memory.
** @param[in] size Bytes of the memory.
** @return Nonzero if they are.
*/
CSIM_API int csimIsBoardMemory(const void *p, unsigned int size);

#ifdef __cplusplus
}
#endif

#endif /* __CSIMSTATS_H__ */
