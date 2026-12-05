#pragma once

#include <array>
#include <cstdint>

#include "config/ucie_opcodes.hpp"
#include "config/ucie_protocol.hpp"

// Lightweight payload used across host → UCIe IF → DRAM ctrl → die stubs.
// Later phases can map this onto tlm_generic_payload + extensions.

namespace ai_mem::tlm_types {

constexpr std::size_t kMaxBeBytes = ucie::kMaxPayloadBytes;
constexpr std::size_t kMaxDataBytes = ucie::kMaxPayloadBytes;

enum class UcieStatus : std::uint8_t {
  kOk = 0,
  kBadOpcode,
  kBadTxnId,
  kBadLength,
  kBadAlign,
  kBadByteEnable,
  kNoCredit,
  kDuplicateTxn,
  kCustomUnhandled,
  kDownstreamError,
  kIncomplete,
};

inline constexpr const char* UcieStatusName(UcieStatus s) {
  switch (s) {
    case UcieStatus::kOk:
      return "OK";
    case UcieStatus::kBadOpcode:
      return "BAD_OPCODE";
    case UcieStatus::kBadTxnId:
      return "BAD_TXN_ID";
    case UcieStatus::kBadLength:
      return "BAD_LENGTH";
    case UcieStatus::kBadAlign:
      return "BAD_ALIGN";
    case UcieStatus::kBadByteEnable:
      return "BAD_BYTE_ENABLE";
    case UcieStatus::kNoCredit:
      return "NO_CREDIT";
    case UcieStatus::kDuplicateTxn:
      return "DUPLICATE_TXN";
    case UcieStatus::kCustomUnhandled:
      return "CUSTOM_UNHANDLED";
    case UcieStatus::kDownstreamError:
      return "DOWNSTREAM_ERROR";
    case UcieStatus::kIncomplete:
      return "INCOMPLETE";
  }
  return "UNKNOWN_STATUS";
}

struct MemRequest {
  ucie::Opcode opcode{ucie::Opcode::kRead};
  std::uint64_t address{0};
  std::uint32_t length{0};  // bytes
  std::uint64_t data{0};    // scalar shortcut for smoke / die stub
  std::array<std::uint8_t, kMaxDataBytes> payload{};
  bool payload_valid{false};
  std::array<std::uint8_t, kMaxBeBytes> byte_enable{};
  bool byte_enable_valid{false};
  std::uint64_t txn_id{0};
  // QoS / multi-stream metadata (consumed by QosArbiter; ignored elsewhere).
  std::uint8_t priority{1};     // 0=lowest .. 3=highest
  std::uint32_t stream_id{0};   // logical stream / channel owner
  UcieStatus status{UcieStatus::kIncomplete};
};

struct MemResponse {
  std::uint64_t txn_id{0};
  bool ok{true};
  UcieStatus status{UcieStatus::kOk};
  std::uint64_t data{0};
  std::uint64_t latency_cycles{0};
};

}  // namespace ai_mem::tlm_types
