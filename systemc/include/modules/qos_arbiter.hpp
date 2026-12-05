#pragma once

#include <cstdint>
#include <deque>
#include <iostream>
#include <systemc>
#include <tlm>
#include <tlm_utils/multi_passthrough_target_socket.h>
#include <tlm_utils/simple_initiator_socket.h>
#include <vector>

#include "config/qos.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

// Front-end QoS arbiter: N stream initiators → one UCIe/DRAM path.
// Concurrent b_transport callers enqueue; a scheduler picks by policy.
SC_MODULE(QosArbiter) {
  tlm_utils::multi_passthrough_target_socket<QosArbiter> target_socket;
  tlm_utils::simple_initiator_socket<QosArbiter> initiator_socket;

  SC_CTOR(QosArbiter)
      : target_socket("target_socket"),
        initiator_socket("initiator_socket"),
        policy_(qos::Policy::kStrictPriority),
        verbose_(false),
        granted_(0),
        enqueued_(0) {
    target_socket.register_b_transport(this, &QosArbiter::b_transport);
    SC_THREAD(scheduler);
  }

  void set_policy(qos::Policy p) { policy_ = p; }
  qos::Policy policy() const { return policy_; }
  void set_verbose(bool v) { verbose_ = v; }

  void set_stream_weight(std::uint32_t stream_id, std::uint32_t weight) {
    ensure_stream(stream_id);
    weights_[stream_id] = weight == 0 ? 1 : weight;
  }

  std::uint64_t grants_for_stream(std::uint32_t stream_id) const {
    if (stream_id >= grants_per_stream_.size()) {
      return 0;
    }
    return grants_per_stream_[stream_id];
  }

  // Grants issued while another request was also queued (contention window).
  std::uint64_t contention_grants_for_stream(std::uint32_t stream_id) const {
    if (stream_id >= contention_grants_.size()) {
      return 0;
    }
    return contention_grants_[stream_id];
  }

  std::uint64_t total_grants() const { return granted_; }
  std::uint64_t total_enqueued() const { return enqueued_; }
  std::uint64_t priority_wins() const { return priority_wins_; }
  std::size_t depth() const { return pending_.size(); }
  std::size_t max_depth_seen() const { return max_depth_seen_; }

  void reset_stats() {
    granted_ = 0;
    enqueued_ = 0;
    priority_wins_ = 0;
    max_depth_seen_ = 0;
    for (auto& g : grants_per_stream_) {
      g = 0;
    }
    for (auto& c : contention_grants_) {
      c = 0;
    }
    for (auto& d : deficit_) {
      d = 0;
    }
  }

  void report(std::ostream& os = std::cout) const {
    os << "[qos] policy=" << qos::PolicyName(policy_) << " granted=" << granted_
       << " enqueued=" << enqueued_ << " depth=" << pending_.size();
    for (std::size_t i = 0; i < grants_per_stream_.size(); ++i) {
      if (grants_per_stream_[i] > 0 ||
          (i < weights_.size() && weights_[i] != qos::kDefaultWeight)) {
        os << " s" << i << "=" << grants_per_stream_[i];
        if (i < contention_grants_.size() && contention_grants_[i] > 0) {
          os << "(c" << contention_grants_[i] << ")";
        }
      }
    }
    os << "\n";
  }

 private:
  struct Pending {
    int socket_id{0};
    tlm::tlm_generic_payload* trans{nullptr};
    sc_core::sc_time* delay{nullptr};
    sc_core::sc_event done;
    std::uint8_t priority{qos::kDefaultPriority};
    std::uint32_t stream_id{0};
    std::uint64_t seq{0};
  };

  void b_transport(int id, tlm::tlm_generic_payload& trans,
                   sc_core::sc_time& delay);
  void scheduler();
  Pending* select_next();
  void ensure_stream(std::uint32_t stream_id);
  void record_grant(std::uint32_t stream_id, bool under_contention);
  std::uint32_t effective_quantum(std::uint32_t stream_id,
                                  std::uint8_t priority) const;

  qos::Policy policy_;
  bool verbose_;
  std::deque<Pending*> pending_;
  sc_core::sc_event request_event_;
  std::vector<std::uint32_t> weights_;
  std::vector<std::int32_t> deficit_;
  std::vector<std::uint64_t> grants_per_stream_;
  std::vector<std::uint64_t> contention_grants_;
  std::uint64_t granted_;
  std::uint64_t enqueued_;
  std::uint64_t priority_wins_{0};
  std::size_t max_depth_seen_{0};
  std::uint64_t next_seq_{1};
  std::uint32_t rr_cursor_{0};
};

}  // namespace ai_mem
