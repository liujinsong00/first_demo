#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <systemc>
#include <vector>

#include "config/dram_timing.hpp"
#include "config/energy_table.hpp"
#include "config/hbm4_geometry.hpp"
#include "config/qos.hpp"
#include "config/ucie_opcodes.hpp"
#include "config/ucie_protocol.hpp"
#include "modules/dram_controller.hpp"
#include "modules/multi_channel_traffic.hpp"
#include "modules/perf_monitor.hpp"
#include "modules/power_monitor.hpp"
#include "modules/qos_arbiter.hpp"
#include "modules/stacked_dram_die.hpp"
#include "modules/traffic_gen.hpp"
#include "modules/ucie_mem_if.hpp"

namespace {

int g_failures = 0;

// Configurable multi-channel stream count (CLI: --channels=N, default 8).
unsigned g_num_channels = 8;
// Optional energy table path (CLI: --energy-table=PATH). Empty → builtin placeholder.
std::string g_energy_table_path;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::cout << "[smoke] FAIL: " << msg << "\n";
    ++g_failures;
  } else {
    std::cout << "[smoke] ok: " << msg << "\n";
  }
}

struct SweepPoint {
  const char* policy;
  double throughput_GBps{0};
  double p50_ns{0};
  double p99_ns{0};
  double relative_power{0};
  std::uint64_t hits{0};
  std::uint64_t misses{0};
};

void record_ok(ai_mem::PerfMonitor& perf, const ai_mem::IssueResult& r,
               std::uint32_t bytes) {
  if (r.ok) {
    perf.record_transaction(r.delay, bytes);
  }
}

// Synthetic AI-ish pattern: streaming activation reads + sparse weight updates.
void run_ai_traffic(ai_mem::TrafficGen& traffic, ai_mem::PerfMonitor& perf,
                    unsigned n_stream, unsigned n_update) {
  using ai_mem::ucie::Opcode;
  constexpr std::uint32_t kLine = ai_mem::config::kCacheLineBytes;
  const std::uint64_t act_base = 0x800000;
  const std::uint64_t wgt_base = 0xC00000;

  for (unsigned i = 0; i < n_stream; ++i) {
    const std::uint64_t addr = act_base + static_cast<std::uint64_t>(i) * kLine;
    auto rd = traffic.issue(Opcode::kRead, addr, kLine);
    record_ok(perf, rd, kLine);
  }
  for (unsigned i = 0; i < n_update; ++i) {
    const std::uint64_t addr =
        wgt_base + static_cast<std::uint64_t>(i) * (kLine * 17);
    auto wr = traffic.issue(Opcode::kWrite, addr, kLine, 0xA100ULL + i);
    record_ok(perf, wr, kLine);
  }
}

SweepPoint run_policy_sweep(ai_mem::TrafficGen& traffic, ai_mem::DramController& ctrl,
                            ai_mem::PerfMonitor& perf, ai_mem::PowerMonitor& power,
                            ai_mem::DramController::PagePolicy policy,
                            const char* name) {
  ctrl.set_page_policy(policy);
  ctrl.reset_stats();
  ctrl.set_verbose(false);
  perf.reset();
  power.reset();
  perf.mark_window_start();

  run_ai_traffic(traffic, perf, /*n_stream=*/48, /*n_update=*/16);

  perf.mark_window_end();
  power.finalize_from_busy();
  const double lat_ns = perf.avg_latency_ns() * static_cast<double>(perf.txn_count());
  if (lat_ns > static_cast<double>(power.busy_cycles()) * ai_mem::dram::kClockNs) {
    power.finalize_window(lat_ns);
  }

  SweepPoint p;
  p.policy = name;
  p.throughput_GBps = perf.throughput_GBps();
  p.p50_ns = perf.p50_latency_ns();
  p.p99_ns = perf.p99_latency_ns();
  p.relative_power = power.relative_power();
  p.hits = ctrl.stats().row_hits;
  p.misses = ctrl.stats().row_misses;

  std::cout << "[sweep] policy=" << name
            << " thr_GBps=" << p.throughput_GBps << " p50_ns=" << p.p50_ns
            << " p99_ns=" << p.p99_ns << " rel_power=" << p.relative_power
            << " hits=" << p.hits << " misses=" << p.misses << "\n";
  perf.report();
  power.report();
  ctrl.report();
  ctrl.set_verbose(true);
  return p;
}

SC_MODULE(SmokeDriver) {
  ai_mem::TrafficGen& traffic;
  ai_mem::UcieMemIf& ucie;
  ai_mem::DramController& ctrl;
  ai_mem::StackedDramDie& die;
  ai_mem::PerfMonitor& perf;
  ai_mem::PowerMonitor& power;
  ai_mem::QosArbiter& qos;
  ai_mem::MultiChannelTraffic& multi;
  std::vector<SweepPoint>& sweep_out;

  SmokeDriver(sc_core::sc_module_name name, ai_mem::TrafficGen& tg,
              ai_mem::UcieMemIf& ifc, ai_mem::DramController& dram,
              ai_mem::StackedDramDie& stacked, ai_mem::PerfMonitor& pf,
              ai_mem::PowerMonitor& pw, ai_mem::QosArbiter& q,
              ai_mem::MultiChannelTraffic& mch, std::vector<SweepPoint>& sweep)
      : sc_module(name),
        traffic(tg),
        ucie(ifc),
        ctrl(dram),
        die(stacked),
        perf(pf),
        power(pw),
        qos(q),
        multi(mch),
        sweep_out(sweep) {
    SC_THREAD(run_tests);
  }

  void run_tests() {
    wait(sc_core::SC_ZERO_TIME);

    using ai_mem::ucie::Opcode;
    using ai_mem::tlm_types::UcieStatus;
    constexpr std::uint32_t kLine = ai_mem::config::kCacheLineBytes;

    perf.mark_window_start();

    std::cout << "\n=== TC1: WRITE path ===\n";
    {
      auto wr = traffic.issue(Opcode::kWrite, 0x100, kLine, 0x1111ULL);
      expect(wr.ok, "WRITE accepted");
      record_ok(perf, wr, kLine);
    }

    std::cout << "\n=== TC2: READ path ===\n";
    {
      auto rd = traffic.issue(Opcode::kRead, 0x100, kLine);
      expect(rd.ok && rd.data == 0x1111ULL, "READ-after-WRITE returns stored data");
      record_ok(perf, rd, kLine);
    }

    std::cout << "\n=== TC3: WRITE_WITH_BE path ===\n";
    {
      std::array<std::uint8_t, ai_mem::tlm_types::kMaxBeBytes> be{};
      be.fill(0x00);
      for (std::uint32_t i = 0; i < 16; ++i) {
        be[i] = 0xFF;
      }
      auto wrbe = traffic.issue(Opcode::kWriteWithBe, 0x200, kLine, 0xBEULL, be);
      expect(wrbe.ok, "WRITE_WITH_BE accepted");
      record_ok(perf, wrbe, kLine);
    }

    std::cout << "\n=== TC4: protocol rejects ===\n";
    {
      auto bad_len = traffic.issue(Opcode::kRead, 0x300, 0);
      expect(!bad_len.ok && bad_len.status == UcieStatus::kBadLength,
             "zero-length READ rejected");
      auto missing_be =
          traffic.issue(Opcode::kWriteWithBe, 0x300, kLine, 0x1, std::nullopt);
      expect(!missing_be.ok && missing_be.status == UcieStatus::kBadByteEnable,
             "WRITE_WITH_BE without BE rejected");
      std::array<std::uint8_t, ai_mem::tlm_types::kMaxBeBytes> zero_be{};
      auto zero_mask =
          traffic.issue(Opcode::kWriteWithBe, 0x300, kLine, 0x1, zero_be);
      expect(!zero_mask.ok && zero_mask.status == UcieStatus::kBadByteEnable,
             "all-zero BE rejected");
      auto bad_op = traffic.issue(static_cast<Opcode>(0x55), 0x300, kLine);
      expect(!bad_op.ok && bad_op.status == UcieStatus::kBadOpcode,
             "unknown opcode rejected");
      auto custom = traffic.issue(Opcode::kCustomBase, 0x300, kLine);
      expect(!custom.ok && custom.status == UcieStatus::kCustomUnhandled,
             "custom opcode without handler rejected");
    }

    std::cout << "\n=== TC5: credit exhaustion + restore ===\n";
    {
      expect(ucie.credits_available() == ucie.max_credits(),
             "credits fully restored after happy-path traffic");
      ucie.set_request_credits(0);
      auto no_cred = traffic.issue(Opcode::kRead, 0x400, kLine);
      expect(!no_cred.ok && no_cred.status == UcieStatus::kNoCredit,
             "READ rejected when credits==0");
      ucie.set_request_credits(4);
      auto after = traffic.issue(Opcode::kRead, 0x400, kLine);
      expect(after.ok, "READ accepted after credits replenished");
      record_ok(perf, after, kLine);
    }

    std::cout << "\n=== TC6: duplicate txn id ===\n";
    {
      ucie.debug_force_outstanding(999);
      auto dup = traffic.issue(Opcode::kWrite, 0x500, kLine, 0xD, std::nullopt,
                               /*forced_txn_id=*/999);
      expect(!dup.ok && dup.status == UcieStatus::kDuplicateTxn,
             "duplicate txn_id rejected");
      ucie.debug_clear_outstanding(999);
    }

    std::cout << "\n=== TC7: mixed RD/WR/WR_BE burst ===\n";
    {
      int ok_count = 0;
      for (int i = 0; i < 9; ++i) {
        const std::uint64_t addr =
            static_cast<std::uint64_t>(0x1000 + i * kLine);
        ai_mem::IssueResult r;
        switch (i % 3) {
          case 0:
            r = traffic.issue(Opcode::kWrite, addr, kLine, 0xA0ULL + i);
            break;
          case 1:
            r = traffic.issue(Opcode::kRead, addr, kLine);
            break;
          default: {
            std::array<std::uint8_t, ai_mem::tlm_types::kMaxBeBytes> be{};
            be.fill(0xFF);
            r = traffic.issue(Opcode::kWriteWithBe, addr, kLine, 0xB0ULL + i, be);
            break;
          }
        }
        if (r.ok) {
          ++ok_count;
          record_ok(perf, r, kLine);
        }
      }
      expect(ok_count == 9, "mixed burst all accepted");
    }

    std::cout << "\n=== TC8: DRAM row-hit vs row-miss latency ===\n";
    {
      const std::uint64_t base = 0x200000;
      auto wr = traffic.issue(Opcode::kWrite, base, kLine, 0xCACEULL);
      record_ok(perf, wr, kLine);
      auto hit_rd = traffic.issue(Opcode::kRead, base, kLine);
      expect(hit_rd.ok && hit_rd.data == 0xCACEULL, "row-hit READ returns data");
      record_ok(perf, hit_rd, kLine);
      const std::uint64_t other_row = base + (1ULL << 26);
      auto miss_rd = traffic.issue(Opcode::kRead, other_row, kLine);
      expect(miss_rd.ok && miss_rd.delay > hit_rd.delay,
             "row-miss latency exceeds row-hit latency");
      record_ok(perf, miss_rd, kLine);
    }

    std::cout << "\n=== TC9: refresh insertion ===\n";
    {
      const auto refs_before = ctrl.stats().refreshes;
      const auto map = ai_mem::DramController::map_address(0x300000);
      ctrl.debug_force_refresh_due(map.channel);
      auto rd = traffic.issue(Opcode::kRead, 0x300000, kLine);
      expect(rd.ok && ctrl.stats().refreshes == refs_before + 1, "refresh issued");
      record_ok(perf, rd, kLine);
    }

    std::cout << "\n=== TC10: address map geometry ===\n";
    {
      const auto a0 = ai_mem::DramController::map_address(0);
      const auto a1 = ai_mem::DramController::map_address(kLine);
      expect(a0.channel == 0 && a1.channel == 1, "sequential lines stripe channels");
      const auto pinned = ai_mem::DramController::map_address(
          ai_mem::ChannelLineAddress(7, 3));
      expect(pinned.channel == 7, "ChannelLineAddress pins channel");
    }

    std::cout << "\n=== TC11: energy hooks wired ===\n";
    {
      expect(ctrl.stats().activates > 0, "controller recorded activates");
      expect(die.stored_lines() > 0, "die retained written lines");
    }

    std::cout << "\n=== TC12: perf collectors (pre-sweep window) ===\n";
    {
      perf.mark_window_end();
      expect(perf.txn_count() > 0, "perf recorded transactions");
      expect(perf.throughput_GBps() > 0.0, "throughput_GBps > 0");
      expect(perf.p50_latency_ns() > 0.0, "p50 latency > 0");
      expect(perf.p99_latency_ns() >= perf.p50_latency_ns(), "p99 >= p50");
      perf.report();
    }

    std::cout << "\n=== TC13: AI-ish traffic + page-policy sweep ===\n";
    {
      ucie.set_request_credits(ai_mem::ucie::kDefaultRequestCredits);

      auto open_pt =
          run_policy_sweep(traffic, ctrl, perf, power,
                           ai_mem::DramController::PagePolicy::kOpenPage, "open");
      auto close_pt =
          run_policy_sweep(traffic, ctrl, perf, power,
                           ai_mem::DramController::PagePolicy::kClosePage, "close");
      sweep_out.push_back(open_pt);
      sweep_out.push_back(close_pt);

      expect(open_pt.hits > close_pt.hits,
             "open-page records more row hits than close-page");
      expect(open_pt.throughput_GBps > 0.0 && close_pt.throughput_GBps > 0.0,
             "both policies report throughput");
      expect(open_pt.relative_power > 0.0 && close_pt.relative_power > 0.0,
             "both policies report relative power");
      expect(open_pt.p50_ns <= close_pt.p50_ns * 1.05,
             "open-page p50 not meaningfully worse than close-page");
    }

    std::cout << "\n=== TC14: power rates ===\n";
    {
      expect(power.activate_events() > 0, "power saw activates");
      expect(power.relative_energy() > 0.0, "relative energy > 0");
      expect(power.relative_power() > 0.0, "relative power > 0");
      power.report();
    }

    std::cout << "\n=== TC15: multi-channel concurrent traffic (N="
              << g_num_channels << ") ===\n";
    {
      ucie.set_request_credits(64);
      qos.set_policy(ai_mem::qos::Policy::kFifo);
      qos.reset_stats();
      ctrl.reset_stats();
      ctrl.set_verbose(false);
      ctrl.set_page_policy(ai_mem::DramController::PagePolicy::kOpenPage);

      multi.configure_channel_stripe(/*txns_per_stream=*/6,
                                     /*base_priority=*/1);
      multi.run_all();

      unsigned ok_streams = 0;
      for (const auto& st : multi.last_stats()) {
        if (st.ok == st.issued && st.issued > 0) {
          ++ok_streams;
        }
        std::cout << "[multi] stream=" << st.stream_id << " ch=" << st.channel
                  << " ok=" << st.ok << "/" << st.issued << "\n";
      }
      expect(ok_streams == multi.num_streams(),
             "all multi-channel streams completed OK");
      expect(ctrl.active_channel_count() == multi.num_streams(),
             "DRAM saw accesses on all N channels");
      expect(qos.total_grants() ==
                 static_cast<std::uint64_t>(multi.num_streams()) * 6ull,
             "QoS granted every multi-channel txn");
      qos.report();
      ctrl.report();
      ctrl.set_verbose(true);
    }

    std::cout << "\n=== TC16: QoS strict priority under contention ===\n";
    if (multi.num_streams() < 2) {
      std::cout << "[smoke] skip TC16 (need --channels>=2 for multi-stream QoS)\n";
    } else {
      ucie.set_request_credits(64);
      qos.set_policy(ai_mem::qos::Policy::kStrictPriority);
      qos.reset_stats();
      ctrl.set_verbose(false);

      // Two channel streams, same txn count; s0 high prio, s1 low.
      const auto sid_hi = multi.stream(0).config().stream_id;
      const auto sid_lo = multi.stream(1).config().stream_id;
      expect(sid_hi != ai_mem::qos::kHostStreamId &&
                 sid_lo != ai_mem::qos::kHostStreamId && sid_hi != sid_lo,
             "channel stream ids distinct from host and each other");

      multi.set_stream_transactions(0, 12);
      multi.set_stream_transactions(1, 12);
      multi.set_stream_priority(0, 3);
      multi.set_stream_priority(1, 0);
      for (unsigned i = 2; i < multi.num_streams(); ++i) {
        multi.set_stream_transactions(i, 0);
      }

      multi.stream(0).arm();
      multi.stream(1).arm();
      if (!multi.stream(0).done()) {
        wait(multi.stream(0).done_event());
      }
      if (!multi.stream(1).done()) {
        wait(multi.stream(1).done_event());
      }

      const auto high_g = qos.grants_for_stream(sid_hi);
      const auto low_g = qos.grants_for_stream(sid_lo);
      std::cout << "[qos] high_grants=" << high_g << " low_grants=" << low_g
                << " priority_wins=" << qos.priority_wins()
                << " max_depth=" << qos.max_depth_seen() << "\n";
      expect(high_g == 12 && low_g == 12, "both priority streams completed");
      expect(qos.max_depth_seen() >= 2, "streams overlapped in QoS queue");
      expect(qos.priority_wins() > 0,
             "strict priority preferred high over low while both pending");
      qos.report();
      ctrl.set_verbose(true);
    }

    std::cout << "\n=== TC17: weighted-fair QoS + energy absolute hooks ===\n";
    {
      if (multi.num_streams() < 2) {
        std::cout << "[smoke] skip WFQ multi-stream (need --channels>=2)\n";
      } else {
        ucie.set_request_credits(64);
        qos.set_policy(ai_mem::qos::Policy::kWeightedFair);
        qos.reset_stats();
        const auto sid_hi = multi.stream(0).config().stream_id;
        const auto sid_lo = multi.stream(1).config().stream_id;
        qos.set_stream_weight(sid_hi, 3);
        qos.set_stream_weight(sid_lo, 1);
        ctrl.set_verbose(false);

        multi.set_stream_transactions(0, 24);
        multi.set_stream_transactions(1, 24);
        multi.set_stream_priority(0, 1);
        multi.set_stream_priority(1, 1);
        for (unsigned i = 2; i < multi.num_streams(); ++i) {
          multi.set_stream_transactions(i, 0);
        }
        multi.stream(0).arm();
        multi.stream(1).arm();
        if (!multi.stream(0).done()) {
          wait(multi.stream(0).done_event());
        }
        if (!multi.stream(1).done()) {
          wait(multi.stream(1).done_event());
        }
        expect(qos.grants_for_stream(sid_hi) == 24 &&
                   qos.grants_for_stream(sid_lo) == 24,
               "weighted-fair drained both streams");
        const auto c_hi = qos.contention_grants_for_stream(sid_hi);
        const auto c_lo = qos.contention_grants_for_stream(sid_lo);
        std::cout << "[qos] WFQ contention_grants heavy=" << c_hi
                  << " light=" << c_lo << " max_depth=" << qos.max_depth_seen()
                  << "\n";
        expect(qos.max_depth_seen() >= 2, "WFQ streams overlapped");
        expect(c_hi > c_lo,
               "heavier weight got more grants under contention (DRR)");
        qos.report();
        ctrl.set_verbose(true);
      }

      // Absolute power calibration hooks (relative tables remain default).
      power.energy_table().report();
      expect(!power.absolute_enabled(), "absolute scale off by default");
      power.set_absolute_scale(1e-12);  // 1 pJ per relative unit (placeholder)
      expect(power.absolute_enabled(), "absolute scale enabled via hook");
      power.finalize_from_busy();
      if (power.relative_power() > 0.0) {
        expect(power.power_mw() > 0.0, "power_mW reports when scale set");
        expect(power.energy_joules() > 0.0, "energy_J reports when scale set");
      }
      power.energy_table().clear_absolute_scale();
      expect(!power.absolute_enabled(), "absolute scale cleared");
      expect(power.power_mw() == 0.0, "mW gated when relative-only");
    }

    std::cout << "\n=== TC18: absolute power calibration (PLACEHOLDER tables) ===\n";
    {
      ucie.set_request_credits(ai_mem::ucie::kDefaultRequestCredits);
      ctrl.set_page_policy(ai_mem::DramController::PagePolicy::kOpenPage);
      ctrl.set_verbose(false);
      ctrl.reset_stats();
      perf.reset();
      power.reset();

      bool loaded = false;
      if (!g_energy_table_path.empty()) {
        loaded = power.load_energy_table(g_energy_table_path.c_str());
        expect(loaded, "load_energy_table from --energy-table path");
      } else {
#ifdef AI_MEM_DATA_DIR
        const std::string bundled =
            std::string(AI_MEM_DATA_DIR) + "/energy_placeholder_hbm.table";
        loaded = power.load_energy_table(bundled.c_str());
        if (!loaded) {
          std::cout << "[calib] bundled table missing (" << bundled
                    << "); applying builtin PlaceholderHbmIsh()\n";
          power.apply_placeholder_hbm_ish();
          loaded = true;
        } else {
          std::cout << "[calib] loaded bundled PLACEHOLDER table: " << bundled
                    << "\n";
        }
#else
        power.apply_placeholder_hbm_ish();
        loaded = true;
        std::cout << "[calib] applied builtin PlaceholderHbmIsh()\n";
#endif
        expect(loaded, "placeholder energy table available");
      }

      expect(power.absolute_enabled(), "absolute reporting enabled after load");
      // Default/bundled path must be PLACEHOLDER; user --energy-table may be silicon
      // (placeholder=0) and must still pass.
      if (g_energy_table_path.empty()) {
        expect(power.is_placeholder(),
               "bundled/default calibration table marked PLACEHOLDER");
      } else if (power.is_placeholder()) {
        std::cout << "[calib] note: loaded table still marked PLACEHOLDER\n";
      } else {
        std::cout << "[calib] note: loaded table is calibrated (placeholder=0)\n";
      }
      power.energy_table().report();

      perf.mark_window_start();
      run_ai_traffic(traffic, perf, /*n_stream=*/48, /*n_update=*/16);
      perf.mark_window_end();
      power.finalize_from_busy();
      const double lat_ns =
          perf.avg_latency_ns() * static_cast<double>(perf.txn_count());
      if (lat_ns > static_cast<double>(power.busy_cycles()) * ai_mem::dram::kClockNs) {
        power.finalize_window(lat_ns);
      }

      std::cout << "[calib] === absolute power report ===\n";
      perf.report();
      power.report();
      std::cout << "[calib] energy_J=" << power.energy_joules()
                << " power_mW=" << power.power_mw()
                << (power.is_placeholder()
                        ? " (PLACEHOLDER — replace table for silicon)\n"
                        : " (calibrated table)\n");

      expect(power.energy_joules() > 0.0, "calib energy_J > 0");
      expect(power.power_mw() > 0.0, "calib power_mW > 0");

      // Also verify scale-only example + reload clearing leftover pj_*.
#ifdef AI_MEM_DATA_DIR
      {
        ai_mem::dram::EnergyTable scale_ex;
        // Seed with absolute pj so a subsequent scale-only load must clear them.
        scale_ex = ai_mem::dram::EnergyTable::PlaceholderHbmIsh();
        expect(scale_ex.has_absolute_pj(), "seeded pj before scale reload");
        const std::string scale_path =
            std::string(AI_MEM_DATA_DIR) + "/energy_scale_example.table";
        const bool scale_ok = scale_ex.load_from_file(scale_path.c_str());
        expect(scale_ok && scale_ex.joules_per_relative_unit > 0.0,
               "scale example table loads");
        expect(scale_ex.placeholder, "scale example marked placeholder");
        expect(!scale_ex.has_absolute_pj(),
               "scale reload cleared leftover pj_* from prior table");

        // Explicit placeholder=0 must win even if the path contains "placeholder".
        // Write under /tmp with "placeholder" in the filename (not the source data dir).
        {
          const std::string override_path =
              "/tmp/ai_mem_placeholder_silicon_override.table";
          {
            std::ofstream out(override_path);
            out << "# synthetic silicon override; path contains 'placeholder'\n";
            out << "placeholder = 0\n";
            out << "pj_read = 10\n";
            out << "pj_write = 12\n";
            out << "pj_activate = 20\n";
            out << "pj_precharge = 15\n";
            out << "pj_refresh = 25\n";
            out << "pj_idle = 0.1\n";
          }
          expect(override_path.find("placeholder") != std::string::npos,
                 "temp path contains placeholder substring for heuristic");
          ai_mem::dram::EnergyTable silicon;
          silicon = ai_mem::dram::EnergyTable::PlaceholderHbmIsh();
          expect(silicon.placeholder, "seeded PLACEHOLDER before override load");
          const bool ok = silicon.load_from_file(override_path.c_str());
          expect(ok && !silicon.placeholder,
                 "explicit placeholder=0 respected despite path substring");
          // Failed load must not wipe prior calibration.
          {
            ai_mem::dram::EnergyTable keep = silicon;
            const bool bad = keep.load_from_file("/tmp/ai_mem_empty_or_missing.table");
            expect(!bad && keep.absolute_enabled() && !keep.placeholder,
                   "failed load leaves previous calibrated table intact");
          }
          std::remove(override_path.c_str());
        }
      }
#endif

      // Restore relative-only for any post checks.
      power.set_energy_table(ai_mem::dram::EnergyTable{});
      expect(!power.absolute_enabled(), "restored relative-only energy table");
      ctrl.set_verbose(true);
    }

    ctrl.set_page_policy(ai_mem::DramController::PagePolicy::kOpenPage);
    ucie.report();
    ctrl.report();
    die.report();
    qos.report();
    sc_core::sc_stop();
  }
};

}  // namespace

int sc_main(int argc, char* argv[]) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    const std::string ch_key = "--channels=";
    const std::string et_key = "--energy-table=";
    if (arg.rfind(ch_key, 0) == 0) {
      const int n = std::atoi(arg.c_str() + ch_key.size());
      if (n >= 1 && n <= static_cast<int>(ai_mem::config::kNumChannels)) {
        g_num_channels = static_cast<unsigned>(n);
      }
    } else if (arg.rfind(et_key, 0) == 0) {
      g_energy_table_path = arg.substr(et_key.size());
    }
  }

  std::cout << "AI Memory SystemC smoke sim (UCIe + DRAM + QoS + perf/power)\n";
  std::cout << "HBM4-like geometry: channels=" << ai_mem::config::kNumChannels
            << " PCs=" << ai_mem::config::kNumPseudoChannels
            << " banks/PC=" << ai_mem::config::kBanksPerPseudoChannel
            << " stack=" << ai_mem::config::kStackHeight
            << " SID=" << ai_mem::config::kNumSid
            << " ch/die=" << ai_mem::config::kChannelsPerDie
            << " capacity_GB=" << (ai_mem::config::kCapacityBytes >> 30) << "\n";
  std::cout << "Multi-channel traffic N=" << g_num_channels
            << " (override with --channels=N)\n";
  if (!g_energy_table_path.empty()) {
    std::cout << "Energy table override: " << g_energy_table_path << "\n";
  } else {
    std::cout << "Energy calib: bundled PLACEHOLDER HBM-ish table "
                 "(--energy-table=PATH to override)\n";
  }

  ai_mem::TrafficGen traffic("traffic_gen");
  ai_mem::QosArbiter qos("qos_arbiter");
  ai_mem::UcieMemIf ucie("ucie_mem_if");
  ai_mem::DramController ctrl("dram_controller");
  ai_mem::StackedDramDie die("stacked_dram_die");
  ai_mem::PerfMonitor perf("perf_monitor");
  ai_mem::PowerMonitor power("power_monitor");
  ai_mem::MultiChannelTraffic multi(g_num_channels, "mch");
  std::vector<SweepPoint> sweep;

  traffic.enable_auto_run(false);
  ctrl.set_power_monitor(&power);
  qos.set_policy(ai_mem::qos::Policy::kFifo);

  // traffic + N channel streams → QoS → UCIe → DRAM → die
  traffic.initiator_socket.bind(qos.target_socket);
  multi.bind_all(qos.target_socket);
  qos.initiator_socket.bind(ucie.target_socket);
  ucie.initiator_socket.bind(ctrl.target_socket);
  ctrl.initiator_socket.bind(die.target_socket);

  SmokeDriver driver("smoke_driver", traffic, ucie, ctrl, die, perf, power, qos,
                     multi, sweep);

  sc_core::sc_start();

  std::cout << "\n=== Sweep summary (throughput vs latency vs power) ===\n";
  for (const auto& p : sweep) {
    std::cout << "  " << p.policy << ": thr=" << p.throughput_GBps
              << " GB/s  p50=" << p.p50_ns << " ns  p99=" << p.p99_ns
              << " ns  rel_power=" << p.relative_power
              << "  hits=" << p.hits << " misses=" << p.misses << "\n";
  }

  expect(die.access_count() >= 12, "die saw successful mem accesses");
  expect(ucie.outstanding_count() == 0, "UCIe outstanding drained");
  expect(!sweep.empty(), "sweep produced points");

  if (g_failures == 0) {
    std::cout << "[smoke] PASS\n";
    return 0;
  }
  std::cout << "[smoke] FAIL (" << g_failures << " checks)\n";
  return 1;
}
