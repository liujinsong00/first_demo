#include "modules/qos_arbiter.hpp"

#include <algorithm>

namespace ai_mem {

void QosArbiter::ensure_stream(std::uint32_t stream_id) {
  if (stream_id >= weights_.size()) {
    weights_.resize(stream_id + 1, qos::kDefaultWeight);
    deficit_.resize(stream_id + 1, 0);
    grants_per_stream_.resize(stream_id + 1, 0);
    contention_grants_.resize(stream_id + 1, 0);
  }
}

void QosArbiter::record_grant(std::uint32_t stream_id, bool under_contention) {
  ensure_stream(stream_id);
  ++grants_per_stream_[stream_id];
  ++granted_;
  if (under_contention) {
    ++contention_grants_[stream_id];
  }
}

std::uint32_t QosArbiter::effective_quantum(std::uint32_t stream_id,
                                            std::uint8_t priority) const {
  const std::uint32_t w =
      (stream_id < weights_.size()) ? weights_[stream_id] : qos::kDefaultWeight;
  // Priority lightly boosts quantum (weight * (1 + prio/2)), still weight-led.
  return std::max<std::uint32_t>(1, w * (1u + static_cast<std::uint32_t>(priority) / 2u));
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
    for (Pending* p : pending_) {
      if (p != *best && (*best)->priority > p->priority) {
        ++priority_wins_;
        break;
      }
    }
    return *best;
  }

  // Deficit-weighted round-robin (DRR):
  // Visit streams from rr_cursor_. Only refill quantum when that stream is
  // visited and deficit <= 0. Grant one request (cost 1) when deficit > 0.
  // Heavier weights therefore receive more grants under sustained contention.
  const std::size_t n = weights_.size();
  if (n == 0) {
    return pending_.front();
  }

  auto first_pending_for = [&](std::uint32_t sid) -> Pending* {
    Pending* best = nullptr;
    for (Pending* p : pending_) {
      if (p->stream_id != sid) {
        continue;
      }
      if (best == nullptr || p->seq < best->seq) {
        best = p;
      }
    }
    return best;
  };

  for (std::size_t step = 0; step < n; ++step) {
    const std::uint32_t sid =
        (rr_cursor_ + static_cast<std::uint32_t>(step)) % static_cast<std::uint32_t>(n);
    Pending* cand = first_pending_for(sid);
    if (cand == nullptr) {
      continue;
    }
    ensure_stream(sid);
    if (deficit_[sid] <= 0) {
      deficit_[sid] += static_cast<std::int32_t>(
          effective_quantum(sid, cand->priority));
    }
    if (deficit_[sid] > 0) {
      --deficit_[sid];
      rr_cursor_ = (sid + 1) % static_cast<std::uint32_t>(n);
      return cand;
    }
  }
  return pending_.front();
}

void QosArbiter::scheduler() {
  while (true) {
    wait(request_event_);
    while (!pending_.empty()) {
      const bool under_contention = pending_.size() > 1;
      Pending* sel = select_next();
      if (sel == nullptr) {
        break;
      }
      auto it = std::find(pending_.begin(), pending_.end(), sel);
      if (it != pending_.end()) {
        pending_.erase(it);
      }

      if (verbose_) {
        std::cout << "[qos] grant stream=" << sel->stream_id
                  << " prio=" << static_cast<unsigned>(sel->priority)
                  << " seq=" << sel->seq
                  << (under_contention ? " (contention)" : "") << "\n";
      }

      initiator_socket->b_transport(*sel->trans, *sel->delay);
      record_grant(sel->stream_id, under_contention);
      sel->done.notify();
      wait(sc_core::SC_ZERO_TIME);
    }
  }
}

}  // namespace ai_mem
