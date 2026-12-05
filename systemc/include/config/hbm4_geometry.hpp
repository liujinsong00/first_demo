#pragma once

#include <cstdint>

// HBM4-like stacked DRAM geometry (locked scope 2026-12-05).
// Totals: 32 channels, 64 PCs, 16 banks/PC, 16-high, 4 SID, 8 ch/die, 64 GB.

namespace ai_mem::config {

constexpr std::uint32_t kNumChannels = 32;
constexpr std::uint32_t kNumPseudoChannels = 64;  // system-wide PCs
constexpr std::uint32_t kBanksPerPseudoChannel = 16;
constexpr std::uint32_t kStackHeight = 16;        // DRAM dies in stack
constexpr std::uint32_t kNumSid = 4;              // stack IDs
constexpr std::uint32_t kChannelsPerDie = 8;
constexpr std::uint64_t kCapacityBytes = 64ULL * 1024ULL * 1024ULL * 1024ULL;  // 64 GB

// Derived helpers (geometry sanity; controller may refine addressing later).
constexpr std::uint32_t kNumDies = kNumChannels / kChannelsPerDie;  // 4
constexpr std::uint32_t kPseudoChannelsPerChannel = kNumPseudoChannels / kNumChannels;  // 2
constexpr std::uint32_t kBanksPerChannel =
    kPseudoChannelsPerChannel * kBanksPerPseudoChannel;  // 32
constexpr std::uint64_t kBytesPerChannel = kCapacityBytes / kNumChannels;

// Placeholder timing / data-path knobs (refined in later phases).
constexpr std::uint32_t kBurstLength = 16;
constexpr std::uint32_t kDataBusWidthBits = 64;  // per channel (placeholder)
constexpr std::uint32_t kCacheLineBytes = 64;

static_assert(kNumChannels % kChannelsPerDie == 0, "channels must divide evenly by ch/die");
static_assert(kNumPseudoChannels % kNumChannels == 0, "PCs must map evenly onto channels");
static_assert(kNumDies == kNumSid, "die count matches SID count in locked topology");

}  // namespace ai_mem::config
