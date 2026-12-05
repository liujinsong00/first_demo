#pragma once

#include <cstdint>

#include "config/hbm4_geometry.hpp"

// UCIe 4.0 memory-command protocol knobs (v1 model).

namespace ai_mem::ucie {

constexpr std::uint32_t kMaxPayloadBytes = config::kCacheLineBytes;  // 64 B
constexpr std::uint32_t kMinPayloadBytes = 1;
constexpr std::uint32_t kAddressAlignBytes = 1;  // byte-addressable; tighten later
constexpr std::uint32_t kDefaultRequestCredits = 8;
constexpr std::uint32_t kMaxOutstanding = kDefaultRequestCredits;

// Interface encoding overhead (placeholder packing / flit cost).
constexpr double kCmdEncodeNs = 1.0;
constexpr double kRspDecodeNs = 0.5;

}  // namespace ai_mem::ucie
