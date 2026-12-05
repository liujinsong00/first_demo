#include <array>
#include <cstdlib>
#include <iostream>
#include <systemc>

#include "config/dram_timing.hpp"
#include "config/hbm4_geometry.hpp"
#include "config/ucie_opcodes.hpp"
#include "modules/dram_controller.hpp"
#include "modules/perf_monitor.hpp"
#include "modules/power_monitor.hpp"
#include "modules/stacked_dram_die.hpp"
#include "modules/traffic_gen.hpp"
#include "modules/ucie_mem_if.hpp"

namespace {

int g_failures = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::cout << "[smoke] FAIL: " << msg << "\n";
    ++g_failures;
  } else {
    std::cout << "[smoke] ok: " << msg << "\n";
  }
}

SC_MODULE(SmokeDriver) {
  ai_mem::TrafficGen& traffic;
  ai_mem::UcieMemIf& ucie;
  ai_mem::DramController& ctrl;
  ai_mem::StackedDramDie& die;

  SmokeDriver(sc_core::sc_module_name name, ai_mem::TrafficGen& tg,
              ai_mem::UcieMemIf& ifc, ai_mem::DramController& dram,
              ai_mem::StackedDramDie& stacked)
      : sc_module(name), traffic(tg), ucie(ifc), ctrl(dram), die(stacked) {
    SC_THREAD(run_tests);
  }

  void run_tests() {
    wait(sc_core::SC_ZERO_TIME);

    using ai_mem::ucie::Opcode;
    using ai_mem::tlm_types::UcieStatus;
    constexpr std::uint32_t kLine = ai_mem::config::kCacheLineBytes;

    std::cout << "\n=== TC1: WRITE path ===\n";
    {
      auto wr = traffic.issue(Opcode::kWrite, 0x100, kLine, 0x1111ULL);
      expect(wr.ok, "WRITE accepted");
      expect(wr.status == UcieStatus::kOk, "WRITE status OK");
    }

    std::cout << "\n=== TC2: READ path ===\n";
    {
      auto rd = traffic.issue(Opcode::kRead, 0x100, kLine);
      expect(rd.ok, "READ accepted");
      expect(rd.status == UcieStatus::kOk, "READ status OK");
      expect(rd.data == 0x1111ULL, "READ-after-WRITE returns stored data");
    }

    std::cout << "\n=== TC3: WRITE_WITH_BE path (partial mask) ===\n";
    {
      std::array<std::uint8_t, ai_mem::tlm_types::kMaxBeBytes> be{};
      be.fill(0x00);
      for (std::uint32_t i = 0; i < 16; ++i) {
        be[i] = 0xFF;
      }
      auto wrbe =
          traffic.issue(Opcode::kWriteWithBe, 0x200, kLine, 0xBEULL, be);
      expect(wrbe.ok, "WRITE_WITH_BE accepted");
      expect(wrbe.status == UcieStatus::kOk, "WRITE_WITH_BE status OK");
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
      expect(ucie.credits_available() == 4, "credit returned after completion");
      expect(ucie.outstanding_count() == 0, "no leftover outstanding txns");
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
        }
      }
      expect(ok_count == 9, "mixed burst all accepted");
      expect(ucie.credits_acquired() == ucie.credits_released(),
             "credits acquired == released");
    }

    std::cout << "\n=== TC8: DRAM row-hit vs row-miss latency ===\n";
    {
      const std::uint64_t base = 0x200000;
      const auto hits_before = ctrl.stats().row_hits;
      const auto misses_before = ctrl.stats().row_misses;

      auto wr = traffic.issue(Opcode::kWrite, base, kLine, 0xCACEULL);
      expect(wr.ok, "row-miss WRITE ok");

      auto hit_rd = traffic.issue(Opcode::kRead, base, kLine);
      expect(hit_rd.ok && hit_rd.data == 0xCACEULL, "row-hit READ returns data");
      expect(ctrl.stats().row_hits == hits_before + 1, "row-hit counted");

      // +64 MiB moves to a different row in the same bank (see map_address).
      const std::uint64_t other_row = base + (1ULL << 26);
      auto miss_rd = traffic.issue(Opcode::kRead, other_row, kLine);
      expect(miss_rd.ok, "row-miss READ ok");
      expect(ctrl.stats().row_misses >= misses_before + 2,
             "row-misses accumulated");
      expect(miss_rd.delay > hit_rd.delay,
             "row-miss latency exceeds row-hit latency");
    }

    std::cout << "\n=== TC9: refresh insertion ===\n";
    {
      const auto refs_before = ctrl.stats().refreshes;
      const auto map = ai_mem::DramController::map_address(0x300000);
      ctrl.debug_force_refresh_due(map.channel);
      auto rd = traffic.issue(Opcode::kRead, 0x300000, kLine);
      expect(rd.ok, "READ after forced refresh-due ok");
      expect(ctrl.stats().refreshes == refs_before + 1, "refresh issued");
    }

    std::cout << "\n=== TC10: address map geometry ===\n";
    {
      const auto a0 = ai_mem::DramController::map_address(0);
      const auto a1 = ai_mem::DramController::map_address(kLine);
      expect(a0.channel == 0 && a1.channel == 1, "sequential lines stripe channels");
      expect(a0.sid < ai_mem::config::kNumSid, "SID in range");
      expect(a0.pseudo_channel < ai_mem::config::kPseudoChannelsPerChannel,
             "PC in range");
      expect(a0.bank < ai_mem::config::kBanksPerPseudoChannel, "bank in range");
    }

    std::cout << "\n=== TC11: energy hooks wired ===\n";
    {
      expect(ctrl.stats().activates > 0, "controller recorded activates");
      expect(ctrl.stats().precharges >= 0, "precharge counter live");
      expect(die.stored_lines() > 0, "die retained written lines");
    }

    ucie.report();
    ctrl.report();
    die.report();
    sc_core::sc_stop();
  }
};

}  // namespace

int sc_main(int argc, char* argv[]) {
  (void)argc;
  (void)argv;

  std::cout << "AI Memory SystemC smoke sim (UCIe + DRAM ctrl)\n";
  std::cout << "HBM4-like geometry: channels=" << ai_mem::config::kNumChannels
            << " PCs=" << ai_mem::config::kNumPseudoChannels
            << " banks/PC=" << ai_mem::config::kBanksPerPseudoChannel
            << " stack=" << ai_mem::config::kStackHeight
            << " SID=" << ai_mem::config::kNumSid
            << " ch/die=" << ai_mem::config::kChannelsPerDie
            << " capacity_GB=" << (ai_mem::config::kCapacityBytes >> 30) << "\n";
  std::cout << "DRAM timing: tCK=" << ai_mem::dram::kClockNs
            << "ns CL=" << ai_mem::dram::kCL << " RCD=" << ai_mem::dram::kRCD
            << " RP=" << ai_mem::dram::kRP << " REFI=" << ai_mem::dram::kREFI
            << " RFC=" << ai_mem::dram::kRFC << "\n";

  ai_mem::TrafficGen traffic("traffic_gen");
  ai_mem::UcieMemIf ucie("ucie_mem_if");
  ai_mem::DramController ctrl("dram_controller");
  ai_mem::StackedDramDie die("stacked_dram_die");
  ai_mem::PerfMonitor perf("perf_monitor");
  ai_mem::PowerMonitor power("power_monitor");

  traffic.enable_auto_run(false);
  ctrl.set_power_monitor(&power);

  traffic.initiator_socket.bind(ucie.target_socket);
  ucie.initiator_socket.bind(ctrl.target_socket);
  ctrl.initiator_socket.bind(die.target_socket);

  SmokeDriver driver("smoke_driver", traffic, ucie, ctrl, die);

  sc_core::sc_start();

  std::cout << "[smoke] die_accesses=" << die.access_count() << "\n";
  std::cout << "[smoke] ucie_accepted=" << ucie.accepted_count()
            << " rejected=" << ucie.rejected_count()
            << " completed=" << ucie.completed_count() << "\n";
  power.report();

  expect(die.access_count() >= 12, "die saw successful mem accesses");
  expect(ucie.outstanding_count() == 0, "UCIe outstanding drained");
  expect(ucie.credits_available() == ucie.max_credits(),
         "UCIe credits restored at end");
  expect(power.relative_energy() > 0.0, "relative energy > 0 from DRAM events");

  if (g_failures == 0) {
    std::cout << "[smoke] PASS\n";
    return 0;
  }
  std::cout << "[smoke] FAIL (" << g_failures << " checks)\n";
  return 1;
}
