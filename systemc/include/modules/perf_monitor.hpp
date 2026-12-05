#pragma once

#include <cstdint>
#include <iostream>
#include <systemc>

namespace ai_mem {

// Performance monitor stub: latency / throughput collectors (phase 5).
SC_MODULE(PerfMonitor) {
  SC_CTOR(PerfMonitor)
      : txn_count_(0),
        total_latency_cycles_(0),
        total_bytes_(0) {}

  void record_transaction(std::uint64_t latency_cycles, std::uint32_t bytes) {
    ++txn_count_;
    total_latency_cycles_ += latency_cycles;
    total_bytes_ += bytes;
  }

  void report(std::ostream& os = std::cout) const {
    os << "[perf] txns=" << txn_count_
       << " bytes=" << total_bytes_
       << " sum_latency_cycles=" << total_latency_cycles_;
    if (txn_count_ > 0) {
      os << " avg_latency_cycles="
         << (static_cast<double>(total_latency_cycles_) /
             static_cast<double>(txn_count_));
    }
    os << "\n";
  }

  std::uint64_t txn_count() const { return txn_count_; }
  std::uint64_t total_bytes() const { return total_bytes_; }

 private:
  std::uint64_t txn_count_;
  std::uint64_t total_latency_cycles_;
  std::uint64_t total_bytes_;
};

}  // namespace ai_mem
