#include "modules/ucie_mem_if.hpp"

#include <iostream>

namespace ai_mem {

bool UcieMemIf::decode_and_validate(const tlm_types::MemRequest& req) const {
  switch (req.opcode) {
    case ucie::Opcode::kRead:
    case ucie::Opcode::kWrite:
      return req.length > 0;
    case ucie::Opcode::kWriteWithBe:
      return req.length > 0 && req.byte_enable_valid;
    default:
      // Hook for future custom/atomics: reject until implemented.
      if (ucie::IsCustomOpcode(req.opcode)) {
        std::cout << "[ucie_mem_if] custom opcode not implemented: "
                  << static_cast<unsigned>(req.opcode) << "\n";
      }
      return false;
  }
}

void UcieMemIf::b_transport(tlm::tlm_generic_payload& trans,
                            sc_core::sc_time& delay) {
  auto* req = reinterpret_cast<tlm_types::MemRequest*>(trans.get_data_ptr());
  if (req == nullptr || trans.get_data_length() < sizeof(tlm_types::MemRequest)) {
    trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
    return;
  }

  if (!decode_and_validate(*req)) {
    trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
    return;
  }

  std::cout << "[ucie_mem_if] " << ucie::OpcodeName(req->opcode)
            << " txn=" << req->txn_id << "\n";

  // Interface overhead stub (credits / packing modeled later).
  delay += sc_core::sc_time(1, sc_core::SC_NS);
  initiator_socket->b_transport(trans, delay);
}

}  // namespace ai_mem
