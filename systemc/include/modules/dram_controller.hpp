#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>

#include "config/hbm4_geometry.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

// HBM4-like DRAM controller skeleton: channel/PC/bank mapping stubs.
SC_MODULE(DramController) {
  tlm_utils::simple_target_socket<DramController> target_socket;
  tlm_utils::simple_initiator_socket<DramController> initiator_socket;

  SC_CTOR(DramController)
      : target_socket("target_socket"),
        initiator_socket("initiator_socket") {
    target_socket.register_b_transport(this, &DramController::b_transport);
  }

  struct AddressMap {
    std::uint32_t channel{0};
    std::uint32_t pseudo_channel{0};
    std::uint32_t bank{0};
    std::uint32_t sid{0};
    std::uint64_t row_col{0};
  };

  static AddressMap map_address(std::uint64_t address);

 private:
  void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);
};

}  // namespace ai_mem
