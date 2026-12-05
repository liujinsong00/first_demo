#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>

#include "config/ucie_opcodes.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

// UCIe 4.0 memory command interface (v1: READ / WRITE / WRITE_WITH_BE).
// Custom/atomics opcodes reserved via kCustomBase+.
SC_MODULE(UcieMemIf) {
  tlm_utils::simple_target_socket<UcieMemIf> target_socket;
  tlm_utils::simple_initiator_socket<UcieMemIf> initiator_socket;

  SC_CTOR(UcieMemIf)
      : target_socket("target_socket"),
        initiator_socket("initiator_socket") {
    target_socket.register_b_transport(this, &UcieMemIf::b_transport);
  }

 private:
  void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);
  bool decode_and_validate(const tlm_types::MemRequest& req) const;
};

}  // namespace ai_mem
