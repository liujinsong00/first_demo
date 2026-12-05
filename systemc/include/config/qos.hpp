#pragma once

#include <cstdint>

#include "config/hbm4_geometry.hpp"

// Basic QoS knobs for multi-stream / multi-channel traffic.

namespace ai_mem::qos {

constexpr std::uint32_t kMaxStreams = config::kNumChannels;  // up to 1 stream / channel
constexpr std::uint8_t kNumPriorityLevels = 4;               // 0=lowest .. 3=highest
constexpr std::uint8_t kDefaultPriority = 1;
constexpr std::uint32_t kDefaultWeight = 1;

// Distinct logical stream ids: host TrafficGen vs channel streams.
constexpr std::uint32_t kHostStreamId = 0;
constexpr std::uint32_t kFirstChannelStreamId = 1;

enum class Policy : std::uint8_t {
  kFifo = 0,             // arrival order (no reordering)
  kStrictPriority = 1,   // higher priority always first; FIFO within level
  kWeightedFair = 2,     // deficit-weighted round-robin (quantum ∝ weight)
};

inline constexpr const char* PolicyName(Policy p) {
  switch (p) {
    case Policy::kFifo:
      return "fifo";
    case Policy::kStrictPriority:
      return "strict_priority";
    case Policy::kWeightedFair:
      return "weighted_fair";
  }
  return "unknown";
}

}  // namespace ai_mem::qos
