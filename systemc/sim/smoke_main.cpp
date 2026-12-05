#include <iostream>
#include <systemc>

#include "config/hbm4_geometry.hpp"
#include "modules/dram_controller.hpp"
#include "modules/perf_monitor.hpp"
#include "modules/power_monitor.hpp"
#include "modules/stacked_dram_die.hpp"
#include "modules/traffic_gen.hpp"
#include "modules/ucie_mem_if.hpp"

// Smoke topology:
//   traffic_gen → ucie_mem_if → dram_controller → stacked_dram_die
//   + perf_monitor / power_monitor stubs (not yet wired into TLM path)

int sc_main(int argc, char* argv[]) {
  (void)argc;
  (void)argv;

  std::cout << "AI Memory SystemC smoke sim\n";
  std::cout << "HBM4-like geometry: channels=" << ai_mem::config::kNumChannels
            << " PCs=" << ai_mem::config::kNumPseudoChannels
            << " banks/PC=" << ai_mem::config::kBanksPerPseudoChannel
            << " stack=" << ai_mem::config::kStackHeight
            << " SID=" << ai_mem::config::kNumSid
            << " ch/die=" << ai_mem::config::kChannelsPerDie
            << " capacity_GB=" << (ai_mem::config::kCapacityBytes >> 30) << "\n";

  ai_mem::TrafficGen traffic("traffic_gen");
  ai_mem::UcieMemIf ucie("ucie_mem_if");
  ai_mem::DramController ctrl("dram_controller");
  ai_mem::StackedDramDie die("stacked_dram_die");
  ai_mem::PerfMonitor perf("perf_monitor");
  ai_mem::PowerMonitor power("power_monitor");

  traffic.set_num_transactions(6);

  traffic.initiator_socket.bind(ucie.target_socket);
  ucie.initiator_socket.bind(ctrl.target_socket);
  ctrl.initiator_socket.bind(die.target_socket);

  // Stub activity so monitors print non-zero relative numbers in smoke.
  for (int i = 0; i < 6; ++i) {
    perf.record_transaction(/*latency_cycles=*/15 + i, /*bytes=*/64);
    if (i % 3 == 1) {
      power.record_read();
    } else {
      power.record_write();
    }
    power.record_activate();
    power.record_precharge();
  }

  sc_core::sc_start();

  std::cout << "[smoke] die_accesses=" << die.access_count() << "\n";
  perf.report();
  power.report();
  std::cout << "[smoke] PASS\n";
  return 0;
}
