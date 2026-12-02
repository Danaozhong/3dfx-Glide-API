/**
 * @file
 * @brief The board memory that the units of a chip work on.
 */
#ifndef CSIM_CHIP_CONTEXT_H
#define CSIM_CHIP_CONTEXT_H

#include "glide_headers.h"

namespace csim {

/// @brief TMUs of the chip.
constexpr int kNumTmus = 2;

/**
 * @name Chip field of a 3D register address, see SST_CHIP_MASK in h3defs.h.
 *
 * Chip field 0 addresses all units.
 * @{
 */
constexpr int kChipFieldShift = 10;
constexpr FxU32 kRegisterMask = 0x3FF;
constexpr FxU32 kChipFbi = 0x1;
constexpr FxU32 kChipTmu0 = 0x2;  ///< TMU t is kChipTmu0 << t.
/// @}

/**
 * @brief The scanlines of a chip with SLI, decoded from sliCtrl.
 *
 * With SLI (scan-line interleave), the chips of a board render alternating
 * bands of scanlines: a chip renders row y if (y & renderMask) is its
 * compareMask. Its memory holds only its own rows, without the bits of the
 * band number that select the chip.
 *
 * The chip decides on the row before the y origin, and flips the row in its
 * memory: with a bottom y origin, row y goes to memory row
 * yOrigin - memoryRow(y). So software swaps compareMask, and divides yOrigin
 * by the number of chips. The video unit shows the bands of the index of the
 * chip (cfgVideoCtrl1), see scanOut. Unless the frame has whole bands of all
 * chips (480 rows do not with 4 chips), the flipped bands land in the wrong
 * places.
 */
struct Sli {
  bool enabled = false;
  FxU32 renderMask = 0;   ///< The bits of a row that select the chip.
  FxU32 compareMask = 0;  ///< Those bits of the rows of this chip.
  FxU32 scanMask = 0;     ///< The bits of the row in a band.
  int bandShift = 0;      ///< log2 of the band height.
  int chipShift = 0;      ///< log2 of the number of chips.

  /**
   * @brief Decodes the register.
   * @param[in] sliCtrl The value of sliCtrl.
   */
  static Sli decode(FxU32 sliCtrl)
  {
    Sli sli;
    sli.enabled = (sliCtrl & SST_SLI_CONTROL_SLI_ENABLE) != 0;
    sli.renderMask = (sliCtrl & SST_SLI_CONTROL_RENDER_MASK) >> SST_SLI_CONTROL_RENDER_MASK_SHIFT;
    sli.compareMask = (sliCtrl & SST_SLI_CONTROL_COMPARE_MASK) >> SST_SLI_CONTROL_COMPARE_MASK_SHIFT;
    sli.scanMask = (sliCtrl & SST_SLI_CONTROL_SCAN_MASK) >> SST_SLI_CONTROL_SCAN_MASK_SHIFT;
    while ((sli.scanMask >> sli.bandShift) & 1) sli.bandShift++;
    sli.chipShift = static_cast<int>((sliCtrl & SST_SLI_CONTROL_LOG2_CHIP_COUNT) >>
                                     SST_SLI_CONTROL_LOG2_CHIP_COUNT_SHIFT);
    return sli;
  }

  /**
   * @brief The rows that the video unit of a chip shows.
   * @param[in] chipId Index of the chip on its board.
   */
  Sli scanOut(FxU32 chipId) const
  {
    Sli lines = *this;
    lines.compareMask = (chipId << bandShift) & renderMask;
    return lines;
  }

  /**
   * @brief True if the chip renders a row.
   * @param[in] row The row, before the y origin is applied.
   */
  bool owns(int row) const { return !enabled || ((static_cast<FxU32>(row) & renderMask) == compareMask); }

  /**
   * @brief The row in the memory of the chip.
   * @param[in] row A row of the chip.
   */
  int memoryRow(int row) const
  {
    if (!enabled || (row < 0)) return row;
    return ((row >> (bandShift + chipShift)) << bandShift) | (row & static_cast<int>(scanMask));
  }

  /**
   * @brief The row of the frame that a row of the chip goes to with a bottom
   * y origin, -1 if it is above the frame.
   * @param[in] row A row of the chip, before the y origin is applied.
   * @param[in] yOrigin The bottom y origin, in rows of the memory of the chip.
   * @param[in] chipId Index of the chip on its board.
   */
  int flipRow(int row, int yOrigin, FxU32 chipId) const
  {
    const int flipped = yOrigin - memoryRow(row);
    if (!enabled || (flipped < 0)) return flipped;
    const int band = static_cast<int>(scanOut(chipId).compareMask);
    return ((flipped >> bandShift) << (bandShift + chipShift)) | band | (flipped & static_cast<int>(scanMask));
  }
};

/// @brief The board memory and statistics, shared by the units of a chip.
struct ChipContext {
  FxU8 *base = nullptr;        ///< Address space of the board, see Board.
  FxU32 fbSize = 0;            ///< Bytes of frame buffer at SST_RAW_LFB_OFFSET.
  CsimStats *stats = nullptr;  ///< Statistics of the chip.
  FxU32 chipId = 0;            ///< Index of the chip on its board, its bit in chipMask.
  Sli sli;                     ///< The SLI configuration, from sliCtrl.

  /// @brief The 3D registers.
  SstRegs &sst() const { return *reinterpret_cast<SstRegs *>(base + SST_3D_OFFSET); }
  /**
   * @brief The registers of a TMU, at the address of its chip field.
   * @param[in] tmu The TMU, 0 to kNumTmus - 1.
   */
  SstRegs &tmu(int tmu) const
  {
    return *reinterpret_cast<SstRegs *>(base + SST_3D_OFFSET + ((kChipTmu0 << tmu) << kChipFieldShift));
  }
  /// @brief The I/O registers.
  SstIORegs &io() const { return *reinterpret_cast<SstIORegs *>(base + SST_IO_OFFSET); }
  /// @brief The first byte of the frame buffer.
  FxU8 *frameBuffer() const { return base + SST_RAW_LFB_OFFSET; }
  /**
   * @brief The row of the frame buffer that a row of the chip goes to.
   * @param[in] row The row, before the y origin is applied.
   * @param[in] flip True for a bottom y origin.
   * @param[in] yOrigin The bottom y origin.
   */
  int frameRow(int row, bool flip, int yOrigin) const { return flip ? sli.flipRow(row, yOrigin, chipId) : row; }
};

}  // namespace csim

#endif  // CSIM_CHIP_CONTEXT_H
