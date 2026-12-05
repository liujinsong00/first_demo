#include <cstdlib>
#include <iostream>
#include <string>
#include <systemc>
#include <vector>

#include "config/dram_timing.hpp"
#include "config/energy_table.hpp"
#include "config/hbm4_geometry.hpp"
#include "config/ucie_opcodes.hpp"
#include "config/ucie_protocol.hpp"
#include "modules/dram_controller.hpp"
#include "modules/perf_monitor.hpp"
#include "modules/power_monitor.hpp"
#include "modules/qos_arbiter.hpp"
#include "modules/stacked_dram_die.hpp"
#include "modules/traffic_gen.hpp"
#include "modules/ucie_mem_if.hpp"

// Small absolute-power calibration demo.
// Loads a PLACEHOLDER (or user) energy table, runs AI-ish traffic, prints mW/J.

namespace {

std::string g_table_path;

void run_ai_traffic(ai_mem::TrafficGen& traffic, ai_mem::PerfMonitor& perf,
                    unsigned n_stream, unsigned n_update) {
  using ai_mem::ucie::Opcode;
  constexpr std::uint32_t kLine = ai_mem::config::kCacheLineBytes;
  const std::uint64_t act_base = 0x800000;
  const std::uint64_t wgt_base = 0xC00000;
  for (unsigned i = 0; i < n_stream; ++i) {
    const std::uint64_t addr = act_base + static_cast<std::uint64_t>(i) * kLine;
    auto rd = traffic.issue(Opcode::kRead, addr, kLine);
    if (rd.ok) {
      perf.record_transaction(rd.delay, kLine);
    }
  }
  for (unsigned i = 0; i < n_update; ++i) {
    const std::uint64_t addr =
        wgt_base + static_cast<std::uint64_t>(i) * (kLine * 17);
    auto wr = traffic.issue(Opcode::kWrite, addr, kLine, 0xA100ULL + i);
    if (wr.ok) {
      perf.record_transaction(wr.delay, kLine);
    }
  }
}

SC_MODULE(CalibDriver) {
  ai_mem::TrafficGen& traffic;
  ai_mem::DramController& ctrl;
  ai_mem::PerfMonitor& perf;
  ai_mem::PowerMonitor& power;
  int& exit_code;

  CalibDriver(sc_core::sc_module_name name, ai_mem::TrafficGen& tg,
              ai_mem::DramController& dram, ai_mem::PerfMonitor& pf,
              ai_mem::PowerMonitor& pw, int& code)
      : sc_module(name),
        traffic(tg),
        ctrl(dram),
        perf(pf),
        power(pw),
        exit_code(code) {
    SC_THREAD(run);
  }

  void run() {
    wait(sc_core::SC_ZERO_TIME);
    exit_code = 1;

    bool loaded = false;
    if (!g_table_path.empty()) {
      loaded = power.load_energy_table(g_table_path.c_str());
      if (!loaded) {
        std::cout << "[calib] FAIL: cannot load " << g_table_path << "\n";
        sc_core::sc_stop();
        return;
      }
      std::cout << "[calib] loaded " << g_table_path << "\n";
    } else {
#ifdef AI_MEM_DATA_DIR
      const std::string bundled =
          std::string(AI_MEM_DATA_DIR) + "/energy_placeholder_hbm.table";
      loaded = power.load_energy_table(bundled.c_str());
      if (loaded) {
        std::cout << "[calib] loaded bundled PLACEHOLDER: " << bundled << "\n";
      }
#endif
      if (!loaded) {
        power.apply_placeholder_hbm_ish();
        loaded = true;
        std::cout << "[calib] applied builtin PlaceholderHbmIsh()\n";
      }
    }

    if (!power.absolute_enabled()) {
      std::cout << "[calib] FAIL: table did not enable absolute reporting\n";
      sc_core::sc_stop();
      return;
    }

    std::cout << "[calib] NOTE: values are "
              << (power.is_placeholder() ? "PLACEHOLDER (not silicon)"
                                         : "from provided table")
              << "\n";
    power.energy_table().report();

    ctrl.set_verbose(false);
    ctrl.reset_stats();
    perf.reset();
    power.reset();
    // Re-apply table after reset of counters (table itself persists).
    // power.reset() does not clear the energy table.

    perf.mark_window_start();
    run_ai_traffic(traffic, perf, 48, 16);
    perf.mark_window_end();
    power.finalize_from_busy();
    const double lat_ns =
        perf.avg_latency_ns() * static_cast<double>(perf.txn_count());
    if (lat_ns > static_cast<double>(power.busy_cycles()) * ai_mem::dram::kClockNs) {
      power.finalize_window(lat_ns);
    }

    std::cout << "\n=== Calibration summary ===\n";
    perf.report();
    power.report();
    ctrl.report();
    std::cout << "[calib] energy_J=" << power.energy_joules()
              << " power_mW=" << power.power_mw() << "\n";

    if (power.energy_joules() > 0.0 && power.power_mw() > 0.0) {
      std::cout << "[calib] PASS\n";
      exit_code = 0;
    } else {
      std::cout << "[calib] FAIL (non-positive absolute energy/power)\n";
      exit_code = 1;
    }
    sc_core::sc_stop();
  }
};

}  // namespace

int sc_main(int argc, char* argv[]) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    const std::string key = "--energy-table=";
    if (arg.rfind(key, 0) == 0) {
      g_table_path = arg.substr(key.size());
    } else if (arg == "--help" || arg == "-h") {
      std::cout << "Usage: ai_mem_calib [--energy-table=PATH]\n"
                << "  Default: bundled PLACEHOLDER HBM-ish table\n"
                << "  See systemc/data/ and systemc/README.md\n";
      return 0;
    }
  }

  std::cout << "AI Memory absolute power calibration demo\n";

  ai_mem::TrafficGen traffic("traffic_gen");
  ai_mem::QosArbiter qos("qos_arbiter");
  ai_mem::UcieMemIf ucie("ucie_mem_if");
  ai_mem::DramController ctrl("dram_controller");
  ai_mem::StackedDramDie die("stacked_dram_die");
  ai_mem::PerfMonitor perf("perf_monitor");
  ai_mem::PowerMonitor power("power_monitor");
  int code = 1;

  traffic.enable_auto_run(false);
  ctrl.set_power_monitor(&power);
  ucie.set_request_credits(ai_mem::ucie::kDefaultRequestCredits);

  traffic.initiator_socket.bind(qos.target_socket);
  qos.initiator_socket.bind(ucie.target_socket);
  ucie.initiator_socket.bind(ctrl.target_socket);
  ctrl.initiator_socket.bind(die.target_socket);

  CalibDriver driver("calib_driver", traffic, ctrl, perf, power, code);
  sc_core::sc_start();
  return code;
}
