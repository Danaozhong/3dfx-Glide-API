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
   * @brief True if the chip renders a row of the frame buffer.
   * @param[in] row The row, after the y origin is applied.
   */
  bool owns(int row) const { return !enabled || ((static_cast<FxU32>(row) & renderMask) == compareMask); }

  /**
   * @brief The row in the memory of the chip.
   * @param[in] row A row of the chip, after the y origin is applied.
   */
  int memoryRow(int row) const
  {
    if (!enabled || (row < 0)) return row;
    return ((row >> (bandShift + chipShift)) << bandShift) | (row & static_cast<int>(scanMask));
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
};

}  // namespace csim

#endif  // CSIM_CHIP_CONTEXT_H
