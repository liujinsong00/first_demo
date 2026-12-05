#include "modules/stacked_dram_die.hpp"

#include <algorithm>
#include <iostream>

namespace ai_mem {

void StackedDramDie::b_transport(tlm::tlm_generic_payload& trans,
                                 sc_core::sc_time& delay) {
  auto* req = reinterpret_cast<tlm_types::MemRequest*>(trans.get_data_ptr());
  if (req == nullptr) {
    trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
    return;
  }

  ++access_count_;
  const auto key = line_key(req->address);

  // Data-path only; controller already accounted command timing.
  delay += sc_core::sc_time(0.1, sc_core::SC_NS);

  if (req->opcode == ucie::Opcode::kRead) {
    ++read_count_;
    const auto it = mem_.find(key);
    if (it != mem_.end()) {
      req->data = it->second;
    } else {
      // Unwritten line: deterministic pattern for smoke visibility.
      req->data = 0xD15C000000000000ULL | (key & 0xFFFFFFFFULL);
    }
  } else if (req->opcode == ucie::Opcode::kWrite) {
    ++write_count_;
    mem_[key] = req->data;
  } else if (req->opcode == ucie::Opcode::kWriteWithBe) {
    ++write_count_;
    std::uint64_t merged = 0;
    const auto it = mem_.find(key);
    if (it != mem_.end()) {
      merged = it->second;
    }
    // Smoke uses scalar data; apply BE on the first min(8, length) bytes.
    const std::uint32_t n = std::min<std::uint32_t>(req->length, 8);
    for (std::uint32_t i = 0; i < n; ++i) {
      if (req->byte_enable_valid && req->byte_enable[i] == 0xFF) {
        const auto shift = static_cast<std::uint64_t>(i) * 8ULL;
        const std::uint64_t mask = 0xFFULL << shift;
        merged = (merged & ~mask) | (req->data & mask);
      }
    }
    mem_[key] = merged;
  }

  std::cout << "[dram_die] access#" << access_count_ << " txn=" << req->txn_id
            << " key=" << key << "\n";

  trans.set_response_status(tlm::TLM_OK_RESPONSE);
}

}  // namespace ai_mem
