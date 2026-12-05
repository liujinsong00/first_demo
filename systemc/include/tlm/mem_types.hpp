#pragma once

#include <array>
#include <cstdint>

#include "config/ucie_opcodes.hpp"

// Lightweight payload used across host → UCIe IF → DRAM ctrl → die stubs.
// Later phases can map this onto tlm_generic_payload + extensions.

namespace ai_mem::tlm_types {

constexpr std::size_t kMaxBeBytes = 64;

struct MemRequest {
  ucie::Opcode opcode{ucie::Opcode::kRead};
  std::uint64_t address{0};
  std::uint32_t length{0};  // bytes
  std::uint64_t data{0};    // placeholder scalar payload for smoke
  std::array<std::uint8_t, kMaxBeBytes> byte_enable{};
  bool byte_enable_valid{false};
  std::uint64_t txn_id{0};
};

struct MemResponse {
  std::uint64_t txn_id{0};
  bool ok{true};
  std::uint64_t data{0};
  std::uint64_t latency_cycles{0};
};

}  // namespace ai_mem::tlm_types
