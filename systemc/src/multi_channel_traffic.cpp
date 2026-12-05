#include "modules/multi_channel_traffic.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <string>

#include "config/ucie_opcodes.hpp"

namespace ai_mem {

IssueResult ChannelStream::issue(ucie::Opcode opcode, std::uint64_t addr,
                                 std::uint32_t len, std::uint64_t data) {
  tlm_types::MemRequest req;
  req.opcode = opcode;
  req.address = addr;
  req.length = len;
  req.data = data;
  req.txn_id = next_txn_id_++;
  req.priority = cfg_.priority;
  req.stream_id = cfg_.stream_id;

  tlm::tlm_generic_payload trans;
  sc_core::sc_time delay = sc_core::SC_ZERO_TIME;

  trans.set_command(opcode == ucie::Opcode::kRead ? tlm::TLM_READ_COMMAND
                                                  : tlm::TLM_WRITE_COMMAND);
  trans.set_address(addr);
  trans.set_data_ptr(reinterpret_cast<unsigned char*>(&req));
  trans.set_data_length(sizeof(req));
  trans.set_streaming_width(sizeof(req));
  trans.set_byte_enable_ptr(nullptr);
  trans.set_byte_enable_length(0);
  trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

  initiator_socket->b_transport(trans, delay);
  wait(delay);

  IssueResult result;
  result.ok = !trans.is_response_error() &&
              req.status == tlm_types::UcieStatus::kOk;
  result.status = req.status;
  result.txn_id = req.txn_id;
  result.data = req.data;
  result.delay = delay;

  ++stats_.issued;
  if (result.ok) {
    ++stats_.ok;
    stats_.total_delay += delay;
  }
  return result;
}

void ChannelStream::run() {
  while (true) {
    wait(start_event_);
    if (!enable_) {
      continue;
    }
    enable_ = false;

    const std::uint32_t line = config::kCacheLineBytes;
    const unsigned n = cfg_.num_transactions;

    for (unsigned i = 0; i < n; ++i) {
      const std::uint64_t addr = ChannelLineAddress(cfg_.channel, i);
      if (cfg_.writes && (i % 2 == 0)) {
        issue(ucie::Opcode::kWrite, addr, line,
              0xC0000000ULL | (static_cast<std::uint64_t>(cfg_.stream_id) << 16) |
                  i);
      } else {
        issue(ucie::Opcode::kRead, addr, line);
      }
    }

    done_ = true;
    done_event_.notify();
  }
}

MultiChannelTraffic::MultiChannelTraffic(unsigned num_streams,
                                         const std::string& prefix)
    : prefix_(prefix) {
  const unsigned n =
      std::min(num_streams, static_cast<unsigned>(qos::kMaxStreams));
  streams_.reserve(n);
  for (unsigned i = 0; i < n; ++i) {
    StreamConfig cfg;
    // Channel streams start at kFirstChannelStreamId so they never collide
    // with the host TrafficGen (qos::kHostStreamId).
    cfg.stream_id = qos::kFirstChannelStreamId + i;
    cfg.channel = i % config::kNumChannels;
    cfg.priority = qos::kDefaultPriority;
    cfg.num_transactions = 8;
    cfg.writes = true;
    const std::string name = prefix_ + "_s" + std::to_string(i);
    streams_.push_back(std::make_unique<ChannelStream>(name.c_str(), cfg));
  }
}

void MultiChannelTraffic::configure_channel_stripe(
    unsigned txns_per_stream, std::uint8_t base_priority) {
  for (unsigned i = 0; i < streams_.size(); ++i) {
    streams_[i]->set_num_transactions(txns_per_stream);
    streams_[i]->set_priority(base_priority);
  }
}

void MultiChannelTraffic::set_stream_priority(unsigned i,
                                              std::uint8_t priority) {
  streams_.at(i)->set_priority(priority);
}

void MultiChannelTraffic::set_stream_transactions(unsigned i, unsigned n) {
  streams_.at(i)->set_num_transactions(n);
}

void MultiChannelTraffic::run_all() {
  last_stats_.clear();
  for (auto& s : streams_) {
    s->arm();
  }
  // Wait until every stream signals done.
  for (auto& s : streams_) {
    if (!s->done()) {
      wait(s->done_event());
    }
  }
  last_stats_.reserve(streams_.size());
  for (auto& s : streams_) {
    last_stats_.push_back(s->stats());
  }
}

}  // namespace ai_mem
