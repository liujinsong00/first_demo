#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <vector>

#include "config/hbm4_geometry.hpp"
#include "config/qos.hpp"
#include "modules/traffic_gen.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

// Build an address that maps to `channel` (see DramController::map_address).
inline std::uint64_t ChannelLineAddress(std::uint32_t channel,
                                        std::uint64_t line_in_channel) {
  const std::uint32_t ch = channel % config::kNumChannels;
  const std::uint64_t line =
      static_cast<std::uint64_t>(ch) +
      line_in_channel * static_cast<std::uint64_t>(config::kNumChannels);
  return line * config::kCacheLineBytes;
}

struct StreamConfig {
  std::uint32_t stream_id{0};
  std::uint32_t channel{0};
  std::uint8_t priority{qos::kDefaultPriority};
  unsigned num_transactions{8};
  bool writes{true};  // alternate RD/WR when true; reads-only when false
};

struct StreamStats {
  std::uint32_t stream_id{0};
  std::uint32_t channel{0};
  unsigned issued{0};
  unsigned ok{0};
  sc_core::sc_time total_delay{sc_core::SC_ZERO_TIME};
};

// One concurrent stream pinned to a DRAM channel, with QoS metadata.
SC_MODULE(ChannelStream) {
  tlm_utils::simple_initiator_socket<ChannelStream> initiator_socket;

  ChannelStream(sc_core::sc_module_name name, StreamConfig cfg)
      : sc_module(name),
        initiator_socket("initiator_socket"),
        cfg_(cfg),
        next_txn_id_(1'000'000ull + cfg.stream_id * 100'000ull),
        enable_(false),
        done_(false) {
    SC_THREAD(run);
  }

  void arm() {
    done_ = false;
    stats_ = StreamStats{};
    stats_.stream_id = cfg_.stream_id;
    stats_.channel = cfg_.channel;
    enable_ = true;
    start_event_.notify();
  }

  bool done() const { return done_; }
  const StreamStats& stats() const { return stats_; }
  const StreamConfig& config() const { return cfg_; }
  void set_num_transactions(unsigned n) { cfg_.num_transactions = n; }
  void set_priority(std::uint8_t p) { cfg_.priority = p; }

  IssueResult issue(ucie::Opcode opcode, std::uint64_t addr, std::uint32_t len,
                    std::uint64_t data = 0);

  sc_core::sc_event& done_event() { return done_event_; }

 private:
  void run();

  StreamConfig cfg_;
  std::uint64_t next_txn_id_;
  bool enable_;
  bool done_;
  StreamStats stats_;
  sc_core::sc_event start_event_;
  sc_core::sc_event done_event_;
};

// Spawns / owns N ChannelStream modules (N configurable, ≤ 32).
class MultiChannelTraffic {
 public:
  explicit MultiChannelTraffic(unsigned num_streams,
                               const std::string& prefix = "mch");

  unsigned num_streams() const { return static_cast<unsigned>(streams_.size()); }
  ChannelStream& stream(unsigned i) { return *streams_.at(i); }
  const ChannelStream& stream(unsigned i) const { return *streams_.at(i); }

  // Bind every stream initiator to a multi-passthrough target (QoS arbiter).
  template <typename TargetSocket>
  void bind_all(TargetSocket& target) {
    for (auto& s : streams_) {
      s->initiator_socket.bind(target);
    }
  }

  void configure_channel_stripe(unsigned txns_per_stream,
                                std::uint8_t base_priority = qos::kDefaultPriority);
  void set_stream_priority(unsigned i, std::uint8_t priority);
  void set_stream_transactions(unsigned i, unsigned n);

  // Arm all streams; returns when every stream has finished its burst.
  void run_all();

  const std::vector<StreamStats>& last_stats() const { return last_stats_; }

 private:
  std::vector<std::unique_ptr<ChannelStream>> streams_;
  std::vector<StreamStats> last_stats_;
  std::string prefix_;
};

}  // namespace ai_mem
