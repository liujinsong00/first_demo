#pragma once

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>

// Relative energy-per-event table with hooks for absolute (mW / J) calibration.
// Absolute scale is opt-in: leave joules_per_relative_unit == 0 for relative-only.

namespace ai_mem::dram {

struct EnergyTable {
  // Relative (unitless) weights — default match historical PowerMonitor constants.
  double e_read{1.0};
  double e_write{1.2};
  double e_activate{3.0};
  double e_precharge{2.5};
  double e_refresh{4.0};
  double e_idle{0.05};  // per idle DRAM cycle

  // Absolute calibration (MAR-8): multiply relative energy → Joules.
  // 0.0 means absolute reporting is disabled (relative-only mode).
  double joules_per_relative_unit{0.0};

  // Optional provenance for calibrated tables.
  std::string source{"builtin-relative"};

  bool absolute_enabled() const { return joules_per_relative_unit > 0.0; }

  double to_joules(double relative_energy) const {
    if (!absolute_enabled()) {
      return 0.0;
    }
    return relative_energy * joules_per_relative_unit;
  }

  // relative_power is relative_energy / second → Watts × scale → mW.
  double to_mw(double relative_power) const {
    if (!absolute_enabled()) {
      return 0.0;
    }
    return relative_power * joules_per_relative_unit * 1e3;
  }

  void set_absolute_scale(double joules_per_rel, const char* src = "manual-scale") {
    joules_per_relative_unit = joules_per_rel;
    source = src;
  }

  void clear_absolute_scale() {
    joules_per_relative_unit = 0.0;
    source = "builtin-relative";
  }

  // Stub loader for future calibrated tables. Relative defaults stay until keys appear.
  // Format: one `key=value` per line (whitespace around `=` allowed).
  bool load_from_file(const char* path, std::ostream& err = std::cerr) {
    std::ifstream in(path);
    if (!in) {
      err << "[energy_table] cannot open " << path << "\n";
      return false;
    }
    bool any = false;
    std::string line;
    while (std::getline(in, line)) {
      const auto hash = line.find('#');
      if (hash != std::string::npos) {
        line.resize(hash);
      }
      const auto eq = line.find('=');
      if (eq == std::string::npos) {
        continue;
      }
      auto trim = [](std::string s) {
        const auto b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) {
          return std::string{};
        }
        const auto e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
      };
      const std::string key = trim(line.substr(0, eq));
      const std::string val = trim(line.substr(eq + 1));
      if (key.empty() || val.empty()) {
        continue;
      }
      const double value = std::stod(val);
      any = true;
      if (key == "e_read") {
        e_read = value;
      } else if (key == "e_write") {
        e_write = value;
      } else if (key == "e_activate") {
        e_activate = value;
      } else if (key == "e_precharge") {
        e_precharge = value;
      } else if (key == "e_refresh") {
        e_refresh = value;
      } else if (key == "e_idle") {
        e_idle = value;
      } else if (key == "joules_per_relative_unit") {
        joules_per_relative_unit = value;
      }
    }
    if (any) {
      source = path;
    }
    return any;
  }

  void report(std::ostream& os = std::cout) const {
    os << "[energy_table] source=" << source
       << " e_rd=" << e_read << " e_wr=" << e_write << " e_act=" << e_activate
       << " e_pre=" << e_precharge << " e_ref=" << e_refresh << " e_idle=" << e_idle
       << " J_per_rel=" << joules_per_relative_unit
       << (absolute_enabled() ? " (absolute ON)" : " (relative-only)") << "\n";
  }
};

}  // namespace ai_mem::dram
