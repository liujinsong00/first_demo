#pragma once

#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>

#include "tlm/mem_types.hpp"

namespace ai_mem {

// Host / traffic generator: issues dummy UCIe mem traffic for smoke sims.
SC_MODULE(TrafficGen) {
  tlm_utils::simple_initiator_socket<TrafficGen> initiator_socket;

  SC_CTOR(TrafficGen)
      : initiator_socket("initiator_socket"),
        num_transactions_(8),
        next_txn_id_(1) {
    SC_THREAD(run);
  }

  void set_num_transactions(unsigned n) { num_transactions_ = n; }

 private:
  void run();
  void issue(ucie::Opcode opcode, std::uint64_t addr, std::uint32_t len,
             std::uint64_t data = 0);

  unsigned num_transactions_;
  std::uint64_t next_txn_id_;
};

}  // namespace ai_mem
