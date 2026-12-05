#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <systemc>
#include <vector>

#include "config/dram_timing.hpp"

namespace ai_mem {

// Throughput (GB/s) and latency (p50/p99) collectors.
SC_MODULE(PerfMonitor) {
  SC_CTOR(PerfMonitor)
      : txn_count_(0),
        total_latency_ns_(0.0),
        total_bytes_(0),
        window_start_(sc_core::SC_ZERO_TIME),
        window_end_(sc_core::SC_ZERO_TIME) {}

  void reset() {
    txn_count_ = 0;
    total_latency_ns_ = 0.0;
    total_bytes_ = 0;
    latencies_ns_.clear();
    window_start_ = sc_core::SC_ZERO_TIME;
    window_end_ = sc_core::SC_ZERO_TIME;
  }

  void mark_window_start(sc_core::sc_time t = sc_core::sc_time_stamp()) {
    window_start_ = t;
  }

  void mark_window_end(sc_core::sc_time t = sc_core::sc_time_stamp()) {
    window_end_ = t;
  }

  void record_transaction(sc_core::sc_time latency, std::uint32_t bytes) {
    const double ns = latency.to_seconds() * 1e9;
    ++txn_count_;
    total_latency_ns_ += ns;
    total_bytes_ += bytes;
    latencies_ns_.push_back(ns);
    if (window_end_ < sc_core::sc_time_stamp()) {
      window_end_ = sc_core::sc_time_stamp();
    }
  }

  // Convenience: latency already expressed in DRAM cycles.
  void record_transaction_cycles(std::uint64_t latency_cycles,
                                 std::uint32_t bytes) {
    const double ns =
        static_cast<double>(latency_cycles) * dram::kClockNs;
    record_transaction(sc_core::sc_time(ns, sc_core::SC_NS), bytes);
  }

  std::uint64_t txn_count() const { return txn_count_; }
  std::uint64_t total_bytes() const { return total_bytes_; }

  double window_seconds() const {
    const sc_core::sc_time span =
        (window_end_ > window_start_) ? (window_end_ - window_start_)
                                     : sc_core::SC_ZERO_TIME;
    // Prefer accumulated request latency as activity window if sim time is flat
    // under blocking b_transport (sc_time_stamp may not advance with delay+=).
    const double stamp_s = span.to_seconds();
    const double latency_s = total_latency_ns_ * 1e-9;
    if (stamp_s > 0.0) {
      return stamp_s;
    }
    return latency_s;
  }

  double throughput_GBps() const {
    const double secs = window_seconds();
    if (secs <= 0.0) {
      return 0.0;
    }
    return (static_cast<double>(total_bytes_) / secs) / 1e9;
  }

  double avg_latency_ns() const {
    if (txn_count_ == 0) {
      return 0.0;
    }
    return total_latency_ns_ / static_cast<double>(txn_count_);
  }

  double avg_latency_cycles() const {
    return avg_latency_ns() / dram::kClockNs;
  }

  double percentile_latency_ns(double pct) const {
    if (latencies_ns_.empty()) {
      return 0.0;
    }
    std::vector<double> sorted = latencies_ns_;
    std::sort(sorted.begin(), sorted.end());
    const double clamped = std::min(100.0, std::max(0.0, pct));
    const std::size_t idx = static_cast<std::size_t>(
        (clamped / 100.0) * static_cast<double>(sorted.size() - 1));
    return sorted[idx];
  }

  double p50_latency_ns() const { return percentile_latency_ns(50.0); }
  double p99_latency_ns() const { return percentile_latency_ns(99.0); }
  double p50_latency_cycles() const { return p50_latency_ns() / dram::kClockNs; }
  double p99_latency_cycles() const { return p99_latency_ns() / dram::kClockNs; }

  void report(std::ostream& os = std::cout) const {
    os << "[perf] txns=" << txn_count_ << " bytes=" << total_bytes_
       << " throughput_GBps=" << throughput_GBps()
       << " avg_lat_ns=" << avg_latency_ns()
       << " p50_ns=" << p50_latency_ns() << " p99_ns=" << p99_latency_ns()
       << " avg_lat_cyc=" << avg_latency_cycles()
       << " p50_cyc=" << p50_latency_cycles()
       << " p99_cyc=" << p99_latency_cycles() << "\n";
  }

 private:
  std::uint64_t txn_count_;
  double total_latency_ns_;
  std::uint64_t total_bytes_;
  std::vector<double> latencies_ns_;
  sc_core::sc_time window_start_;
  sc_core::sc_time window_end_;
};

}  // namespace ai_mem
