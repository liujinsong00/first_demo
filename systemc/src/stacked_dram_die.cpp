#include "modules/stacked_dram_die.hpp"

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

  // Minimal die access latency stub.
  delay += sc_core::sc_time(5, sc_core::SC_NS);

  if (req->opcode == ucie::Opcode::kRead) {
    req->data = 0xD15C000000000000ULL | (req->txn_id & 0xFFFFFFFFULL);
  }

  std::cout << "[dram_die] access#" << access_count_ << " txn=" << req->txn_id
            << "\n";

  trans.set_response_status(tlm::TLM_OK_RESPONSE);
}

}  // namespace ai_mem
