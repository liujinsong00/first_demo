#pragma once

#include <array>
#include <cstdint>
#include <iostream>
#include <optional>
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <vector>

#include "config/dram_timing.hpp"
#include "config/hbm4_geometry.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

class PowerMonitor;  // relative energy hooks

// HBM4-like DRAM controller: bank state, FR-FCFS-ish scheduling, refresh.
SC_MODULE(DramController) {
  tlm_utils::simple_target_socket<DramController> target_socket;
  tlm_utils::simple_initiator_socket<DramController> initiator_socket;

  struct AddressMap {
    std::uint32_t channel{0};
    std::uint32_t pseudo_channel{0};
    std::uint32_t bank{0};
    std::uint32_t sid{0};
    std::uint64_t row{0};
    std::uint64_t col{0};
  };

  struct Stats {
    std::uint64_t reads{0};
    std::uint64_t writes{0};
    std::uint64_t row_hits{0};
    std::uint64_t row_misses{0};
    std::uint64_t activates{0};
    std::uint64_t precharges{0};
    std::uint64_t refreshes{0};
    std::uint64_t total_cmd_cycles{0};
    std::array<std::uint64_t, config::kNumChannels> per_channel_accesses{};
  };

  enum class PagePolicy : std::uint8_t {
    kOpenPage = 0,   // keep row open (FR-FCFS hits)
    kClosePage = 1,  // precharge after each column access
  };

  SC_CTOR(DramController);

  void set_power_monitor(PowerMonitor* power) { power_ = power; }
  void set_page_policy(PagePolicy policy) { page_policy_ = policy; }
  PagePolicy page_policy() const { return page_policy_; }
  void set_verbose(bool v) { verbose_ = v; }

  static AddressMap map_address(std::uint64_t address);

  const Stats& stats() const { return stats_; }
  std::uint64_t channel_accesses(std::uint32_t channel) const {
    if (channel >= config::kNumChannels) {
      return 0;
    }
    return stats_.per_channel_accesses[channel];
  }
  // Count how many channels saw at least one access in the current stats window.
  std::uint32_t active_channel_count() const;
  void reset_stats();
  void report(std::ostream& os = std::cout) const;

  // Test helpers.
  void debug_force_refresh_due(std::uint32_t channel);
  sc_core::sc_time channel_time(std::uint32_t channel) const;

 private:
  enum class BankPhase : std::uint8_t { kIdle, kActive };

  struct BankState {
    BankPhase phase{BankPhase::kIdle};
    std::int64_t open_row{-1};
    sc_core::sc_time bank_ready{sc_core::SC_ZERO_TIME};
    sc_core::sc_time act_time{sc_core::SC_ZERO_TIME};  // for tRAS
  };

  struct ChannelState {
    sc_core::sc_time bus_ready{sc_core::SC_ZERO_TIME};
    sc_core::sc_time last_refresh{sc_core::SC_ZERO_TIME};
    sc_core::sc_time local_time{sc_core::SC_ZERO_TIME};
    std::array<sc_core::sc_time, 4> act_history{};  // tFAW ring
    std::uint32_t act_hist_idx{0};
  };

  struct SchedRequest {
    tlm_types::MemRequest* mem{nullptr};
    AddressMap map{};
    bool is_write{false};
    bool done{false};
    sc_core::sc_time enqueue_time{sc_core::SC_ZERO_TIME};
  };

  void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);

  std::size_t bank_index(std::uint32_t channel, std::uint32_t pc,
                         std::uint32_t bank) const;
  void maybe_refresh(std::uint32_t channel, sc_core::sc_time& delay);
  void do_refresh(std::uint32_t channel, sc_core::sc_time& delay);
  void execute_frfcfs(SchedRequest& req, sc_core::sc_time& delay);
  bool is_row_hit(const BankState& bank, std::uint64_t row) const;
  void issue_precharge(std::uint32_t channel, BankState& bank,
                       sc_core::sc_time& delay);
  void issue_activate(std::uint32_t channel, BankState& bank, std::uint64_t row,
                      sc_core::sc_time& delay);
  void issue_column(std::uint32_t channel, BankState& bank, bool is_write,
                    sc_core::sc_time& delay);
  void advance_channel(std::uint32_t channel, sc_core::sc_time t);
  void record_energy(dram::EnergyEvent ev);
  static sc_core::sc_time cycles(std::uint32_t c);

  std::vector<BankState> banks_;
  std::array<ChannelState, config::kNumChannels> channels_{};
  Stats stats_{};
  PowerMonitor* power_{nullptr};
  PagePolicy page_policy_{PagePolicy::kOpenPage};
  bool verbose_{true};
};

}  // namespace ai_mem
