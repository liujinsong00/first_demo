#pragma once

#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>

// Relative energy-per-event table with absolute (mW / J) calibration.
//
// Absolute paths (either is enough to enable absolute reporting):
//   1) joules_per_relative_unit > 0  → scale relative energy → Joules
//   2) pj_* > 0                      → Σ(count × pJ) × 1e-12 → Joules
//
// Builtin PlaceholderHbmIsh() and data/energy_placeholder_hbm.table are
// clearly marked PLACEHOLDERs — not silicon / JEDEC lab measurements.

namespace ai_mem::dram {

struct EnergyTable {
  // Relative (unitless) weights — default match historical PowerMonitor constants.
  double e_read{1.0};
  double e_write{1.2};
  double e_activate{3.0};
  double e_precharge{2.5};
  double e_refresh{4.0};
  double e_idle{0.05};  // per idle DRAM cycle

  // Absolute per-event energy in picojoules (0 = unset for that event).
  // Used when any pj_* is > 0 (absolute_pj mode).
  double pj_read{0.0};
  double pj_write{0.0};
  double pj_activate{0.0};
  double pj_precharge{0.0};
  double pj_refresh{0.0};
  double pj_idle{0.0};  // per idle DRAM cycle

  // Absolute calibration via scale: relative_energy × this → Joules.
  // 0.0 means scale path disabled.
  double joules_per_relative_unit{0.0};

  // Provenance / safety flags.
  std::string source{"builtin-relative"};
  bool placeholder{false};  // true ⇒ not silicon-calibrated

  bool has_absolute_pj() const {
    return pj_read > 0.0 || pj_write > 0.0 || pj_activate > 0.0 ||
           pj_precharge > 0.0 || pj_refresh > 0.0 || pj_idle > 0.0;
  }

  bool absolute_enabled() const {
    return joules_per_relative_unit > 0.0 || has_absolute_pj();
  }

  // PLACEHOLDER HBM-class ballpark command energies for bring-up only.
  // Not derived from a specific JEDEC IDD table or vendor silicon.
  // Replace via load_from_file() when real calibration data exists.
  static EnergyTable PlaceholderHbmIsh() {
    EnergyTable t;
    // Keep relative weights for relative reports.
    t.e_read = 1.0;
    t.e_write = 1.2;
    t.e_activate = 3.0;
    t.e_precharge = 2.5;
    t.e_refresh = 4.0;
    t.e_idle = 0.05;
    // Absolute pJ/event (PLACEHOLDER).
    t.pj_read = 90.0;        // ~64 B column read burst
    t.pj_write = 110.0;      // ~64 B column write burst
    t.pj_activate = 180.0;   // row activate
    t.pj_precharge = 150.0;  // precharge
    t.pj_refresh = 250.0;    // refresh pulse (channel-local model)
    t.pj_idle = 0.4;         // per idle tCK
    t.joules_per_relative_unit = 0.0;  // prefer pj path
    t.source = "placeholder-hbm-ish-builtin";
    t.placeholder = true;
    return t;
  }

  // Scale-only example: 1 pJ per relative energy unit (PLACEHOLDER).
  static EnergyTable PlaceholderScaleOnly() {
    EnergyTable t;
    t.set_absolute_scale(1e-12, "placeholder-scale-1pJ-per-rel");
    t.placeholder = true;
    return t;
  }

  void set_absolute_scale(double joules_per_rel, const char* src = "manual-scale") {
    joules_per_relative_unit = joules_per_rel;
    source = src;
  }

  void clear_absolute_scale() {
    joules_per_relative_unit = 0.0;
    if (!has_absolute_pj()) {
      source = "builtin-relative";
      placeholder = false;
    }
  }

  void clear_absolute_pj() {
    pj_read = pj_write = pj_activate = pj_precharge = pj_refresh = pj_idle = 0.0;
    if (joules_per_relative_unit <= 0.0) {
      source = "builtin-relative";
      placeholder = false;
    }
  }

  double to_joules_from_relative(double relative_energy) const {
    if (joules_per_relative_unit <= 0.0) {
      return 0.0;
    }
    return relative_energy * joules_per_relative_unit;
  }

  // Legacy helper used by older call sites (scale path only).
  double to_joules(double relative_energy) const {
    return to_joules_from_relative(relative_energy);
  }

  double to_mw_from_relative(double relative_power) const {
    if (joules_per_relative_unit <= 0.0) {
      return 0.0;
    }
    return relative_power * joules_per_relative_unit * 1e3;
  }

  double to_mw(double relative_power) const {
    return to_mw_from_relative(relative_power);
  }

  // Absolute energy from picojoule event table (Joules).
  double joules_from_pj(std::uint64_t reads, std::uint64_t writes,
                        std::uint64_t activates, std::uint64_t precharges,
                        std::uint64_t refreshes, std::uint64_t idle_cycles) const {
    if (!has_absolute_pj()) {
      return 0.0;
    }
    const double pj =
        static_cast<double>(reads) * pj_read +
        static_cast<double>(writes) * pj_write +
        static_cast<double>(activates) * pj_activate +
        static_cast<double>(precharges) * pj_precharge +
        static_cast<double>(refreshes) * pj_refresh +
        static_cast<double>(idle_cycles) * pj_idle;
    return pj * 1e-12;
  }

  // Prefer absolute pj table when present; else scale relative energy.
  double absolute_energy_joules(double relative_energy, std::uint64_t reads,
                                std::uint64_t writes, std::uint64_t activates,
                                std::uint64_t precharges, std::uint64_t refreshes,
                                std::uint64_t idle_cycles) const {
    if (has_absolute_pj()) {
      return joules_from_pj(reads, writes, activates, precharges, refreshes,
                            idle_cycles);
    }
    return to_joules_from_relative(relative_energy);
  }

  double absolute_power_mw(double energy_joules, double elapsed_seconds) const {
    if (!absolute_enabled() || elapsed_seconds <= 0.0 || energy_joules <= 0.0) {
      return 0.0;
    }
    return (energy_joules / elapsed_seconds) * 1e3;  // W → mW
  }

  // Format: one `key=value` per line (whitespace around `=` allowed). `#` comments.
  // Keys: e_*, pj_*, joules_per_relative_unit, placeholder=0|1, mode=relative|scale|absolute_pj
  // Parses into a temp table; only commits to *this on success so failed loads
  // leave the previous calibration intact.
  bool load_from_file(const char* path, std::ostream& err = std::cerr) {
    std::ifstream in(path);
    if (!in) {
      err << "[energy_table] cannot open " << path << "\n";
      return false;
    }

    EnergyTable loaded{};
    bool recognized = false;
    bool placeholder_key_seen = false;
    std::string line;
    try {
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
        if (key == "mode") {
          // Informational; pj_* / scale keys drive behavior.
          continue;
        }
        if (key == "placeholder") {
          placeholder_key_seen = true;
          recognized = true;
          loaded.placeholder = (val == "1" || val == "true" || val == "TRUE");
          continue;
        }
        const double value = std::stod(val);
        if (key == "e_read") {
          loaded.e_read = value;
          recognized = true;
        } else if (key == "e_write") {
          loaded.e_write = value;
          recognized = true;
        } else if (key == "e_activate") {
          loaded.e_activate = value;
          recognized = true;
        } else if (key == "e_precharge") {
          loaded.e_precharge = value;
          recognized = true;
        } else if (key == "e_refresh") {
          loaded.e_refresh = value;
          recognized = true;
        } else if (key == "e_idle") {
          loaded.e_idle = value;
          recognized = true;
        } else if (key == "pj_read") {
          loaded.pj_read = value;
          recognized = true;
        } else if (key == "pj_write") {
          loaded.pj_write = value;
          recognized = true;
        } else if (key == "pj_activate") {
          loaded.pj_activate = value;
          recognized = true;
        } else if (key == "pj_precharge") {
          loaded.pj_precharge = value;
          recognized = true;
        } else if (key == "pj_refresh") {
          loaded.pj_refresh = value;
          recognized = true;
        } else if (key == "pj_idle") {
          loaded.pj_idle = value;
          recognized = true;
        } else if (key == "joules_per_relative_unit") {
          loaded.joules_per_relative_unit = value;
          recognized = true;
        }
        // Unknown keys are ignored (do not count as recognized).
      }
    } catch (const std::exception& ex) {
      err << "[energy_table] parse error in " << path << ": " << ex.what()
          << "\n";
      return false;  // leave *this unchanged
    }

    if (!recognized) {
      err << "[energy_table] no recognized keys in " << path << "\n";
      return false;  // leave *this unchanged
    }

    loaded.source = path;
    // Respect an explicit placeholder key. Only infer from the filename when
    // the key is absent (bundled *placeholder* tables).
    if (!placeholder_key_seen) {
      const std::string p(path);
      if (p.find("placeholder") != std::string::npos) {
        loaded.placeholder = true;
      }
    }
    *this = loaded;
    return true;
  }

  void report(std::ostream& os = std::cout) const {
    os << "[energy_table] source=" << source
       << (placeholder ? " PLACEHOLDER" : "")
       << " e_rd=" << e_read << " e_wr=" << e_write << " e_act=" << e_activate
       << " e_pre=" << e_precharge << " e_ref=" << e_refresh << " e_idle=" << e_idle
       << " J_per_rel=" << joules_per_relative_unit;
    if (has_absolute_pj()) {
      os << " pj_rd=" << pj_read << " pj_wr=" << pj_write
         << " pj_act=" << pj_activate << " pj_pre=" << pj_precharge
         << " pj_ref=" << pj_refresh << " pj_idle=" << pj_idle;
    }
    os << (absolute_enabled() ? " (absolute ON)" : " (relative-only)") << "\n";
  }
};

}  // namespace ai_mem::dram
