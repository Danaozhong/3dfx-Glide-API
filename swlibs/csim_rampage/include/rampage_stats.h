/**
 * @file
 * @brief Execution statistics for the Rampage chip simulator.
 */
#ifndef CSIM_RAMPAGE_STATS_H
#define CSIM_RAMPAGE_STATS_H

#include <cstdint>

namespace csim_rampage {

struct RampageStats {
  std::uint64_t mmioWrites = 0;
  std::uint64_t fifoWords = 0;
  std::uint64_t pk1Packets = 0;
  std::uint64_t pk3Packets = 0;
  std::uint64_t pk4Packets = 0;
  std::uint64_t mopPackets = 0;
  std::uint64_t trianglesSubmitted = 0;
  std::uint64_t trianglesCulled = 0;
  std::uint64_t pixelsIn = 0;
  std::uint64_t pixelsDepthFailed = 0;
  std::uint64_t pixelsAlphaFailed = 0;
  std::uint64_t pixelsDrawn = 0;
  std::uint64_t swaps = 0;
};

}  // namespace csim_rampage

#endif  // CSIM_RAMPAGE_STATS_H
