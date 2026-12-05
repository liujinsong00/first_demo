#pragma once

#include <cstdint>
#include <iostream>
#include <systemc>

namespace ai_mem {

// Relative activity-based power model stub.
// power ~= Σ(event_count × relative_energy); absolute mW deferred.
SC_MODULE(PowerMonitor) {
  SC_CTOR(PowerMonitor)
      : read_events_(0),
        write_events_(0),
        activate_events_(0),
        precharge_events_(0),
        refresh_events_(0) {}

  // Relative energy weights (unitless). Calibrate later if absolute data exists.
  static constexpr double kERead = 1.0;
  static constexpr double kEWrite = 1.2;
  static constexpr double kEActivate = 3.0;
  static constexpr double kEPrecharge = 2.5;
  static constexpr double kERefresh = 4.0;

  void record_read() { ++read_events_; }
  void record_write() { ++write_events_; }
  void record_activate() { ++activate_events_; }
  void record_precharge() { ++precharge_events_; }
  void record_refresh() { ++refresh_events_; }

  double relative_energy() const {
    return read_events_ * kERead + write_events_ * kEWrite +
           activate_events_ * kEActivate + precharge_events_ * kEPrecharge +
           refresh_events_ * kERefresh;
  }

  void report(std::ostream& os = std::cout) const {
    os << "[power] relative_energy=" << relative_energy()
       << " (rd=" << read_events_ << " wr=" << write_events_
       << " act=" << activate_events_ << " pre=" << precharge_events_
       << " ref=" << refresh_events_ << ")\n";
  }

 private:
  std::uint64_t read_events_;
  std::uint64_t write_events_;
  std::uint64_t activate_events_;
  std::uint64_t precharge_events_;
  std::uint64_t refresh_events_;
};

}  // namespace ai_mem
