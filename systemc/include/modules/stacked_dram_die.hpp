#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_target_socket.h>

#include "config/hbm4_geometry.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

// Stacked DRAM die model stub (timing + relative energy filled in later).
SC_MODULE(StackedDramDie) {
  tlm_utils::simple_target_socket<StackedDramDie> target_socket;

  SC_CTOR(StackedDramDie)
      : target_socket("target_socket"),
        access_count_(0) {
    target_socket.register_b_transport(this, &StackedDramDie::b_transport);
  }

  std::uint64_t access_count() const { return access_count_; }

 private:
  void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);

  std::uint64_t access_count_;
};

}  // namespace ai_mem
