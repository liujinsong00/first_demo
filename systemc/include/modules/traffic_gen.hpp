#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <vector>

#include "config/qos.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

struct IssueResult {
  bool ok{false};
  tlm_types::UcieStatus status{tlm_types::UcieStatus::kIncomplete};
  std::uint64_t txn_id{0};
  std::uint64_t data{0};
  sc_core::sc_time delay{sc_core::SC_ZERO_TIME};
};

// Host / traffic generator: drives UCIe mem commands for smoke / directed tests.
SC_MODULE(TrafficGen) {
  tlm_utils::simple_initiator_socket<TrafficGen> initiator_socket;

  SC_CTOR(TrafficGen)
      : initiator_socket("initiator_socket"),
        auto_run_(false),
        num_transactions_(8),
        next_txn_id_(1) {
    SC_THREAD(run);
  }

  void enable_auto_run(bool enable) { auto_run_ = enable; }
  void set_num_transactions(unsigned n) { num_transactions_ = n; }

  IssueResult issue(ucie::Opcode opcode, std::uint64_t addr, std::uint32_t len,
                    std::uint64_t data = 0,
                    const std::optional<std::array<std::uint8_t, tlm_types::kMaxBeBytes>>&
                        byte_enable = std::nullopt,
                    std::optional<std::uint64_t> forced_txn_id = std::nullopt,
                    std::uint8_t priority = 1,
                    std::uint32_t stream_id = qos::kHostStreamId);

  const std::vector<IssueResult>& history() const { return history_; }
  void clear_history() { history_.clear(); }

 private:
  void run();

  bool auto_run_;
  unsigned num_transactions_;
  std::uint64_t next_txn_id_;
  std::vector<IssueResult> history_;
};

}  // namespace ai_mem
