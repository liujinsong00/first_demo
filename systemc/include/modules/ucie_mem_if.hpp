#pragma once

#include <cstdint>
#include <functional>
#include <iostream>
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <unordered_set>

#include "config/ucie_opcodes.hpp"
#include "config/ucie_protocol.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

// UCIe 4.0 memory command interface.
// v1 commands: READ / WRITE / WRITE_WITH_BE.
// Custom/atomics: opcodes >= kCustomBase routed through optional handler hook.
SC_MODULE(UcieMemIf) {
  tlm_utils::simple_target_socket<UcieMemIf> target_socket;
  tlm_utils::simple_initiator_socket<UcieMemIf> initiator_socket;

  using CustomHandler =
      std::function<bool(tlm_types::MemRequest& req, sc_core::sc_time& delay)>;

  SC_CTOR(UcieMemIf)
      : target_socket("target_socket"),
        initiator_socket("initiator_socket"),
        request_credits_(ucie::kDefaultRequestCredits),
        max_credits_(ucie::kDefaultRequestCredits),
        outstanding_peak_(0),
        accepted_(0),
        rejected_(0),
        completed_(0),
        credits_acquired_(0),
        credits_released_(0) {
    target_socket.register_b_transport(this, &UcieMemIf::b_transport);
  }

  void set_request_credits(std::uint32_t credits) {
    max_credits_ = credits;
    request_credits_ = credits;
  }

  void set_custom_opcode_handler(CustomHandler handler) {
    custom_handler_ = std::move(handler);
  }

  // Test helper: mark a txn id outstanding without a live transport.
  void debug_force_outstanding(std::uint64_t txn_id) {
    outstanding_.insert(txn_id);
    if (outstanding_.size() > outstanding_peak_) {
      outstanding_peak_ = outstanding_.size();
    }
  }

  void debug_clear_outstanding(std::uint64_t txn_id) {
    outstanding_.erase(txn_id);
  }

  std::uint32_t credits_available() const { return request_credits_; }
  std::uint32_t max_credits() const { return max_credits_; }
  std::size_t outstanding_count() const { return outstanding_.size(); }
  std::size_t outstanding_peak() const { return outstanding_peak_; }
  std::uint64_t accepted_count() const { return accepted_; }
  std::uint64_t rejected_count() const { return rejected_; }
  std::uint64_t completed_count() const { return completed_; }
  std::uint64_t credits_acquired() const { return credits_acquired_; }
  std::uint64_t credits_released() const { return credits_released_; }

  void report(std::ostream& os = std::cout) const;

 private:
  void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);

  tlm_types::UcieStatus decode_and_validate(const tlm_types::MemRequest& req) const;
  bool acquire_credit();
  void release_credit();
  bool track_outstanding(std::uint64_t txn_id);
  void untrack_outstanding(std::uint64_t txn_id);
  bool dispatch_custom(tlm_types::MemRequest& req, sc_core::sc_time& delay);

  std::uint32_t request_credits_;
  std::uint32_t max_credits_;
  std::unordered_set<std::uint64_t> outstanding_;
  std::size_t outstanding_peak_;
  std::uint64_t accepted_;
  std::uint64_t rejected_;
  std::uint64_t completed_;
  std::uint64_t credits_acquired_;
  std::uint64_t credits_released_;
  CustomHandler custom_handler_;
};

}  // namespace ai_mem
