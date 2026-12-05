#include "modules/dram_controller.hpp"

#include <algorithm>
#include <iostream>

#include "modules/power_monitor.hpp"

namespace ai_mem {

DramController::DramController(sc_core::sc_module_name name)
    : sc_module(name),
      target_socket("target_socket"),
      initiator_socket("initiator_socket"),
      banks_(static_cast<std::size_t>(config::kNumChannels) *
             config::kPseudoChannelsPerChannel * config::kBanksPerPseudoChannel),
      power_(nullptr) {
  target_socket.register_b_transport(this, &DramController::b_transport);
}

sc_core::sc_time DramController::cycles(std::uint32_t c) {
  return sc_core::sc_time(dram::CyclesToNs(c), sc_core::SC_NS);
}

std::size_t DramController::bank_index(std::uint32_t channel, std::uint32_t pc,
                                       std::uint32_t bank) const {
  return static_cast<std::size_t>(channel) * config::kPseudoChannelsPerChannel *
             config::kBanksPerPseudoChannel +
         static_cast<std::size_t>(pc) * config::kBanksPerPseudoChannel + bank;
}

DramController::AddressMap DramController::map_address(std::uint64_t address) {
  using namespace config;
  AddressMap m;
  const std::uint64_t line = address / kCacheLineBytes;
  m.channel = static_cast<std::uint32_t>(line % kNumChannels);
  m.pseudo_channel =
      static_cast<std::uint32_t>((line / kNumChannels) % kPseudoChannelsPerChannel);
  m.bank = static_cast<std::uint32_t>(
      (line / (kNumChannels * kPseudoChannelsPerChannel)) % kBanksPerPseudoChannel);
  m.sid = m.channel / kChannelsPerDie;
  const std::uint64_t upper =
      line / (kNumChannels * kPseudoChannelsPerChannel * kBanksPerPseudoChannel);
  // Split remaining bits into row / column (cycle-approx; not JEDEC pinout).
  m.col = upper & 0x3FFULL;         // 10 bits
  m.row = upper >> 10;              // rest
  return m;
}

void DramController::reset_stats() {
  stats_ = Stats{};
  for (auto& bank : banks_) {
    bank = BankState{};
  }
  for (auto& ch : channels_) {
    ch = ChannelState{};
  }
}

std::uint32_t DramController::active_channel_count() const {
  std::uint32_t n = 0;
  for (std::uint32_t c = 0; c < config::kNumChannels; ++c) {
    if (stats_.per_channel_accesses[c] > 0) {
      ++n;
    }
  }
  return n;
}

void DramController::report(std::ostream& os) const {
  os << "[dram_ctrl] policy="
     << (page_policy_ == PagePolicy::kClosePage ? "close" : "open")
     << " rd=" << stats_.reads << " wr=" << stats_.writes
     << " hit=" << stats_.row_hits << " miss=" << stats_.row_misses
     << " act=" << stats_.activates << " pre=" << stats_.precharges
     << " ref=" << stats_.refreshes
     << " cmd_cycles=" << stats_.total_cmd_cycles
     << " active_ch=" << active_channel_count() << "\n";
}

void DramController::debug_force_refresh_due(std::uint32_t channel) {
  if (channel >= config::kNumChannels) {
    return;
  }
  // Make last refresh appear older than tREFI relative to channel local time.
  auto& ch = channels_[channel];
  if (ch.local_time < cycles(dram::kREFI + 1)) {
    ch.local_time = cycles(dram::kREFI + 1);
  }
  ch.last_refresh = sc_core::SC_ZERO_TIME;
}

sc_core::sc_time DramController::channel_time(std::uint32_t channel) const {
  if (channel >= config::kNumChannels) {
    return sc_core::SC_ZERO_TIME;
  }
  return channels_[channel].local_time;
}

void DramController::record_energy(dram::EnergyEvent ev) {
  if (power_ == nullptr) {
    return;
  }
  switch (ev) {
    case dram::EnergyEvent::kActivate:
      power_->record_activate();
      power_->record_busy_cycles(dram::kRCD);
      break;
    case dram::EnergyEvent::kPrecharge:
      power_->record_precharge();
      power_->record_busy_cycles(dram::kRP);
      break;
    case dram::EnergyEvent::kRead:
      power_->record_read();
      power_->record_busy_cycles(dram::kCL + dram::kBL / 2);
      break;
    case dram::EnergyEvent::kWrite:
      power_->record_write();
      power_->record_busy_cycles(dram::kCL + dram::kBL / 2);
      break;
    case dram::EnergyEvent::kRefresh:
      power_->record_refresh();
      power_->record_busy_cycles(dram::kRFC);
      break;
  }
}

void DramController::advance_channel(std::uint32_t channel, sc_core::sc_time t) {
  auto& ch = channels_[channel];
  if (t > ch.local_time) {
    ch.local_time = t;
  }
}

bool DramController::is_row_hit(const BankState& bank, std::uint64_t row) const {
  return bank.phase == BankPhase::kActive &&
         bank.open_row == static_cast<std::int64_t>(row);
}

void DramController::issue_precharge(std::uint32_t channel, BankState& bank,
                                     sc_core::sc_time& delay) {
  auto& ch = channels_[channel];
  sc_core::sc_time t = std::max({ch.local_time, bank.bank_ready,
                                 bank.act_time + cycles(dram::kRAS)});
  // PRE issued at t; bank ready for ACT after tRP.
  bank.bank_ready = t + cycles(dram::kRP);
  bank.phase = BankPhase::kIdle;
  bank.open_row = -1;
  advance_channel(channel, bank.bank_ready);
  delay += cycles(dram::kRP);
  stats_.precharges++;
  stats_.total_cmd_cycles += dram::kRP;
  record_energy(dram::EnergyEvent::kPrecharge);
}

void DramController::issue_activate(std::uint32_t channel, BankState& bank,
                                    std::uint64_t row, sc_core::sc_time& delay) {
  auto& ch = channels_[channel];

  sc_core::sc_time t = std::max(ch.local_time, bank.bank_ready);

  // tRRD vs last activate on channel (approx: use most recent act_history entry).
  sc_core::sc_time last_act = sc_core::SC_ZERO_TIME;
  for (const auto& a : ch.act_history) {
    if (a > last_act) {
      last_act = a;
    }
  }
  if (last_act != sc_core::SC_ZERO_TIME) {
    t = std::max(t, last_act + cycles(dram::kRRD));
  }

  // tFAW: 4th prior activate + tFAW.
  const auto oldest = ch.act_history[ch.act_hist_idx % ch.act_history.size()];
  if (oldest != sc_core::SC_ZERO_TIME) {
    t = std::max(t, oldest + cycles(dram::kFAW));
  }

  bank.act_time = t;
  bank.bank_ready = t + cycles(dram::kRCD);
  bank.phase = BankPhase::kActive;
  bank.open_row = static_cast<std::int64_t>(row);

  ch.act_history[ch.act_hist_idx % ch.act_history.size()] = t;
  ch.act_hist_idx++;

  advance_channel(channel, bank.bank_ready);
  delay += cycles(dram::kRCD);
  stats_.activates++;
  stats_.total_cmd_cycles += dram::kRCD;
  record_energy(dram::EnergyEvent::kActivate);
}

void DramController::issue_column(std::uint32_t channel, BankState& bank,
                                  bool is_write, sc_core::sc_time& delay) {
  auto& ch = channels_[channel];
  sc_core::sc_time t = std::max({ch.local_time, ch.bus_ready, bank.bank_ready});

  // CAS latency + burst occupancy on the data bus.
  const sc_core::sc_time cas = cycles(dram::kCL);
  const sc_core::sc_time burst = cycles(dram::kBL / 2);
  const sc_core::sc_time done = t + cas + burst;

  ch.bus_ready = t + cycles(dram::kCCD);
  if (is_write) {
    bank.bank_ready = std::max(bank.bank_ready, t + cycles(dram::kWR));
  } else {
    bank.bank_ready = std::max(bank.bank_ready, t + cycles(dram::kRTP));
  }

  advance_channel(channel, done);
  delay += cas + burst;
  stats_.total_cmd_cycles += dram::kCL + (dram::kBL / 2);
  record_energy(is_write ? dram::EnergyEvent::kWrite : dram::EnergyEvent::kRead);
}

void DramController::do_refresh(std::uint32_t channel, sc_core::sc_time& delay) {
  auto& ch = channels_[channel];
  sc_core::sc_time t = ch.local_time;

  // Close all banks on this channel, then refresh.
  for (std::uint32_t pc = 0; pc < config::kPseudoChannelsPerChannel; ++pc) {
    for (std::uint32_t b = 0; b < config::kBanksPerPseudoChannel; ++b) {
      auto& bank = banks_[bank_index(channel, pc, b)];
      if (bank.phase == BankPhase::kActive) {
        issue_precharge(channel, bank, delay);
        t = std::max(t, ch.local_time);
      }
      bank.phase = BankPhase::kIdle;
      bank.open_row = -1;
      bank.bank_ready = t + cycles(dram::kRFC);
    }
  }

  ch.last_refresh = t;
  ch.bus_ready = std::max(ch.bus_ready, t + cycles(dram::kRFC));
  advance_channel(channel, t + cycles(dram::kRFC));
  delay += cycles(dram::kRFC);
  stats_.refreshes++;
  stats_.total_cmd_cycles += dram::kRFC;
  record_energy(dram::EnergyEvent::kRefresh);

  if (verbose_) {
    std::cout << "[dram_ctrl] REFRESH ch=" << channel << "\n";
  }
}

void DramController::maybe_refresh(std::uint32_t channel,
                                   sc_core::sc_time& delay) {
  auto& ch = channels_[channel];
  if (ch.local_time >= ch.last_refresh + cycles(dram::kREFI)) {
    do_refresh(channel, delay);
  }
}

void DramController::execute_frfcfs(SchedRequest& req, sc_core::sc_time& delay) {
  // Single-request FR-FCFS: prefer row-buffer hit (column cmd) over activate.
  // Multi-entry queueing can reuse is_row_hit() ranking later.
  const auto& map = req.map;
  auto& bank = banks_[bank_index(map.channel, map.pseudo_channel, map.bank)];

  maybe_refresh(map.channel, delay);

  if (is_row_hit(bank, map.row)) {
    ++stats_.row_hits;
    if (verbose_) {
      std::cout << "[dram_ctrl] HIT txn=" << req.mem->txn_id
                << " ch=" << map.channel << " pc=" << map.pseudo_channel
                << " bank=" << map.bank << " row=" << map.row << "\n";
    }
    issue_column(map.channel, bank, req.is_write, delay);
  } else {
    ++stats_.row_misses;
    if (verbose_) {
      std::cout << "[dram_ctrl] MISS txn=" << req.mem->txn_id
                << " ch=" << map.channel << " pc=" << map.pseudo_channel
                << " bank=" << map.bank << " row=" << map.row;
      if (bank.phase == BankPhase::kActive) {
        std::cout << " (precharge open_row=" << bank.open_row << ")";
      }
      std::cout << "\n";
    }

    if (bank.phase == BankPhase::kActive) {
      issue_precharge(map.channel, bank, delay);
    }
    issue_activate(map.channel, bank, map.row, delay);
    issue_column(map.channel, bank, req.is_write, delay);
  }

  // Close-page policy: precharge after every column access (no row hits next).
  if (page_policy_ == PagePolicy::kClosePage &&
      bank.phase == BankPhase::kActive) {
    issue_precharge(map.channel, bank, delay);
  }

  if (req.is_write) {
    ++stats_.writes;
  } else {
    ++stats_.reads;
  }
  if (map.channel < config::kNumChannels) {
    ++stats_.per_channel_accesses[map.channel];
  }
  req.done = true;
}

void DramController::b_transport(tlm::tlm_generic_payload& trans,
                                 sc_core::sc_time& delay) {
  auto* req = reinterpret_cast<tlm_types::MemRequest*>(trans.get_data_ptr());
  if (req == nullptr) {
    trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
    return;
  }

  SchedRequest sched;
  sched.mem = req;
  sched.map = map_address(req->address);
  sched.is_write = (req->opcode == ucie::Opcode::kWrite ||
                    req->opcode == ucie::Opcode::kWriteWithBe);
  sched.enqueue_time = channels_[sched.map.channel].local_time;

  // FR-FCFS schedule + timing for this request (queue depth 1 for b_transport).
  execute_frfcfs(sched, delay);

  // Data path to stacked die model.
  initiator_socket->b_transport(trans, delay);
}

}  // namespace ai_mem
