#pragma once

#include <cstdint>

// UCIe 4.0 memory-command opcodes for v1 + extensibility hook.

namespace ai_mem::ucie {

enum class Opcode : std::uint8_t {
  kRead = 0x01,
  kWrite = 0x02,
  kWriteWithBe = 0x03,  // write with byte enable
  // Future: custom / atomics land here without breaking v1 decode.
  kCustomBase = 0x80,
  kReserved = 0xFF,
};

inline constexpr bool IsCustomOpcode(Opcode op) {
  return static_cast<std::uint8_t>(op) >= static_cast<std::uint8_t>(Opcode::kCustomBase) &&
         op != Opcode::kReserved;
}

inline constexpr const char* OpcodeName(Opcode op) {
  switch (op) {
    case Opcode::kRead:
      return "READ";
    case Opcode::kWrite:
      return "WRITE";
    case Opcode::kWriteWithBe:
      return "WRITE_WITH_BE";
    case Opcode::kCustomBase:
      return "CUSTOM_BASE";
    case Opcode::kReserved:
      return "RESERVED";
    default:
      return IsCustomOpcode(op) ? "CUSTOM" : "UNKNOWN";
  }
}

}  // namespace ai_mem::ucie
