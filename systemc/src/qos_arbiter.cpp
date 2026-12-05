#include "modules/qos_arbiter.hpp"

#include <algorithm>

namespace ai_mem {

void QosArbiter::ensure_stream(std::uint32_t stream_id) {
  if (stream_id >= weights_.size()) {
    weights_.resize(stream_id + 1, qos::kDefaultWeight);
    deficit_.resize(stream_id + 1, 0);
    grants_per_stream_.resize(stream_id + 1, 0);
  }
}

void QosArbiter::record_grant(std::uint32_t stream_id) {
  ensure_stream(stream_id);
  ++grants_per_stream_[stream_id];
  ++granted_;
}

void QosArbiter::b_transport(int id, tlm::tlm_generic_payload& trans,
                             sc_core::sc_time& delay) {
  auto* req = reinterpret_cast<tlm_types::MemRequest*>(trans.get_data_ptr());
  Pending slot;
  slot.socket_id = id;
  slot.trans = &trans;
  slot.delay = &delay;
  slot.seq = next_seq_++;
  if (req != nullptr) {
    slot.priority = req->priority;
    slot.stream_id = req->stream_id;
  }
  ensure_stream(slot.stream_id);

  pending_.push_back(&slot);
  ++enqueued_;
  if (pending_.size() > max_depth_seen_) {
    max_depth_seen_ = pending_.size();
  }
  request_event_.notify();
  wait(slot.done);
}

QosArbiter::Pending* QosArbiter::select_next() {
  if (pending_.empty()) {
    return nullptr;
  }

  if (policy_ == qos::Policy::kFifo) {
    return pending_.front();
  }

  if (policy_ == qos::Policy::kStrictPriority) {
    auto best = pending_.begin();
    for (auto it = pending_.begin(); it != pending_.end(); ++it) {
      if ((*it)->priority > (*best)->priority ||
          ((*it)->priority == (*best)->priority && (*it)->seq < (*best)->seq)) {
        best = it;
      }
    }
    // Count a priority win when the chosen request outranks another waiter.
    for (Pending* p : pending_) {
      if (p != *best && (*best)->priority > p->priority) {
        ++priority_wins_;
        break;
      }
    }
    return *best;
  }

  // Weighted fair: deficit round-robin. Priority boosts effective weight.
  // Refill deficits until someone is eligible, then pick lowest stream_id with
  // deficit > 0 in round-robin order from rr_cursor_.
  const std::size_t n = weights_.size();
  if (n == 0) {
    return pending_.front();
  }

  auto eligible = [&](Pending* p) {
    ensure_stream(p->stream_id);
    return deficit_[p->stream_id] > 0;
  };

  for (int pass = 0; pass < 64; ++pass) {
    for (Pending* p : pending_) {
      ensure_stream(p->stream_id);
      const std::uint32_t w =
          weights_[p->stream_id] * (1u + static_cast<std::uint32_t>(p->priority));
      if (deficit_[p->stream_id] <= 0) {
        deficit_[p->stream_id] += static_cast<std::int32_t>(w);
      }
    }
    // Scan from cursor for an eligible pending stream.
    for (std::size_t step = 0; step < n; ++step) {
      const std::uint32_t sid = (rr_cursor_ + static_cast<std::uint32_t>(step)) %
                                static_cast<std::uint32_t>(n);
      for (Pending* p : pending_) {
        if (p->stream_id == sid && eligible(p)) {
          rr_cursor_ = (sid + 1) % static_cast<std::uint32_t>(n);
          --deficit_[sid];
          return p;
        }
      }
    }
  }
  return pending_.front();
}

void QosArbiter::scheduler() {
  while (true) {
    wait(request_event_);
    while (!pending_.empty()) {
      Pending* sel = select_next();
      if (sel == nullptr) {
        break;
      }
      // Erase from queue before forward so re-entrant observes updated depth.
      auto it = std::find(pending_.begin(), pending_.end(), sel);
      if (it != pending_.end()) {
        pending_.erase(it);
      }

      if (verbose_) {
        std::cout << "[qos] grant stream=" << sel->stream_id
                  << " prio=" << static_cast<unsigned>(sel->priority)
                  << " seq=" << sel->seq << "\n";
      }

      initiator_socket->b_transport(*sel->trans, *sel->delay);
      record_grant(sel->stream_id);
      sel->done.notify();
      // Yield so waiting stream threads can resume / enqueue more.
      wait(sc_core::SC_ZERO_TIME);
    }
  }
}

}  // namespace ai_mem
