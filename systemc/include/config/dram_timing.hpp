#pragma once

#include <cstdint>

// Cycle-approximate HBM4-like timing (placeholder JEDEC-ish values).
// Absolute calibration deferred; used for relative latency / energy hooks.

namespace ai_mem::dram {

constexpr double kClockNs = 0.5;  // 2 GHz tCK

// Convert cycles → ns helper used by the controller.
inline constexpr double CyclesToNs(std::uint32_t cycles) {
  return static_cast<double>(cycles) * kClockNs;
}

// Core timings (cycles).
constexpr std::uint32_t kCL = 20;     // CAS latency
constexpr std::uint32_t kRCD = 20;    // ACT → RD/WR
constexpr std::uint32_t kRP = 20;     // PRE → ACT
constexpr std::uint32_t kRAS = 45;    // ACT → PRE min
constexpr std::uint32_t kRC = 65;     // ACT → ACT same bank (≈ RAS+RP)
constexpr std::uint32_t kWR = 16;     // write recovery
constexpr std::uint32_t kRTP = 10;    // read → precharge
constexpr std::uint32_t kCCD = 4;     // column-to-column same channel
constexpr std::uint32_t kRRD = 4;     // ACT → ACT different bank
constexpr std::uint32_t kFAW = 16;    // four-activate window
constexpr std::uint32_t kBL = 8;      // burst beats (data bus occupancy ~ BL/2 for DDR-ish)

// Refresh.
constexpr std::uint32_t kREFI = 3900;   // ~3.9 µs @ 0.5 ns → refresh interval cycles
constexpr std::uint32_t kRFC = 350;     // refresh cycle time

// Relative energy event tags (unitless weights live in PowerMonitor).
enum class EnergyEvent : std::uint8_t {
  kActivate,
  kPrecharge,
  kRead,
  kWrite,
  kRefresh,
};

}  // namespace ai_mem::dram
