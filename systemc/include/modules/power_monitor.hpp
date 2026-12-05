#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <systemc>

#include "config/dram_timing.hpp"

namespace ai_mem {

// Relative activity-based power:
//   energy = Σ(event_count × E_event) + idle_cycles × E_idle
//   power  = energy / elapsed_time  (relative units; not absolute mW)
SC_MODULE(PowerMonitor) {
  SC_CTOR(PowerMonitor)
      : read_events_(0),
        write_events_(0),
        activate_events_(0),
        precharge_events_(0),
        refresh_events_(0),
        idle_cycles_(0),
        busy_cycles_(0),
        elapsed_ns_(0.0) {}

  // Relative energy weights (unitless). Calibrate later if absolute data exists.
  static constexpr double kERead = 1.0;
  static constexpr double kEWrite = 1.2;
  static constexpr double kEActivate = 3.0;
  static constexpr double kEPrecharge = 2.5;
  static constexpr double kERefresh = 4.0;
  static constexpr double kEIdle = 0.05;  // per idle DRAM cycle

  void reset() {
    read_events_ = 0;
    write_events_ = 0;
    activate_events_ = 0;
    precharge_events_ = 0;
    refresh_events_ = 0;
    idle_cycles_ = 0;
    busy_cycles_ = 0;
    elapsed_ns_ = 0.0;
  }

  void record_read() { ++read_events_; }
  void record_write() { ++write_events_; }
  void record_activate() { ++activate_events_; }
  void record_precharge() { ++precharge_events_; }
  void record_refresh() { ++refresh_events_; }

  void record_busy_cycles(std::uint64_t cycles) { busy_cycles_ += cycles; }

  // Finalize window: elapsed_ns from measured activity; idle = elapsed - busy.
  void finalize_window(double elapsed_ns) {
    elapsed_ns_ = std::max(0.0, elapsed_ns);
    const double elapsed_cycles = elapsed_ns_ / dram::kClockNs;
    if (elapsed_cycles > static_cast<double>(busy_cycles_)) {
      idle_cycles_ = static_cast<std::uint64_t>(elapsed_cycles) - busy_cycles_;
    } else {
      idle_cycles_ = 0;
    }
  }

  void finalize_from_busy() {
    // When only busy cycles are known (blocking TLM delay accounting).
    elapsed_ns_ = static_cast<double>(busy_cycles_) * dram::kClockNs;
    idle_cycles_ = 0;
  }

  double event_energy() const {
    return read_events_ * kERead + write_events_ * kEWrite +
           activate_events_ * kEActivate + precharge_events_ * kEPrecharge +
           refresh_events_ * kERefresh;
  }

  double relative_energy() const {
    return event_energy() + static_cast<double>(idle_cycles_) * kEIdle;
  }

  double elapsed_seconds() const { return elapsed_ns_ * 1e-9; }

  double relative_power() const {
    const double secs = elapsed_seconds();
    if (secs <= 0.0) {
      return 0.0;
    }
    return relative_energy() / secs;
  }

  double rate_hz(std::uint64_t events) const {
    const double secs = elapsed_seconds();
    if (secs <= 0.0) {
      return 0.0;
    }
    return static_cast<double>(events) / secs;
  }

  std::uint64_t read_events() const { return read_events_; }
  std::uint64_t write_events() const { return write_events_; }
  std::uint64_t activate_events() const { return activate_events_; }
  std::uint64_t precharge_events() const { return precharge_events_; }
  std::uint64_t refresh_events() const { return refresh_events_; }
  std::uint64_t idle_cycles() const { return idle_cycles_; }
  std::uint64_t busy_cycles() const { return busy_cycles_; }

  void report(std::ostream& os = std::cout) const {
    os << "[power] relative_energy=" << relative_energy()
       << " relative_power=" << relative_power()
       << " (rd=" << read_events_ << " wr=" << write_events_
       << " act=" << activate_events_ << " pre=" << precharge_events_
       << " ref=" << refresh_events_ << " idle_cyc=" << idle_cycles_ << ")\n";
    os << "[power] rates_Hz rd=" << rate_hz(read_events_)
       << " wr=" << rate_hz(write_events_) << " act=" << rate_hz(activate_events_)
       << " pre=" << rate_hz(precharge_events_)
       << " ref=" << rate_hz(refresh_events_) << "\n";
  }

 private:
  std::uint64_t read_events_;
  std::uint64_t write_events_;
  std::uint64_t activate_events_;
  std::uint64_t precharge_events_;
  std::uint64_t refresh_events_;
  std::uint64_t idle_cycles_;
  std::uint64_t busy_cycles_;
  double elapsed_ns_;
};

}  // namespace ai_mem
