#pragma once

#include <cstdint>
#include <iostream>
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_target_socket.h>
#include <unordered_map>

#include "config/hbm4_geometry.hpp"
#include "tlm/mem_types.hpp"

namespace ai_mem {

// Stacked DRAM die data-path model (cycle timing owned by DramController).
// Stores scalar smoke payloads; relative energy recorded by the controller.
SC_MODULE(StackedDramDie) {
  tlm_utils::simple_target_socket<StackedDramDie> target_socket;

  SC_CTOR(StackedDramDie)
      : target_socket("target_socket"),
        access_count_(0),
        read_count_(0),
        write_count_(0) {
    target_socket.register_b_transport(this, &StackedDramDie::b_transport);
  }

  std::uint64_t access_count() const { return access_count_; }
  std::uint64_t read_count() const { return read_count_; }
  std::uint64_t write_count() const { return write_count_; }
  std::size_t stored_lines() const { return mem_.size(); }

  void report(std::ostream& os = std::cout) const {
    os << "[dram_die] accesses=" << access_count_ << " rd=" << read_count_
       << " wr=" << write_count_ << " lines=" << mem_.size() << "\n";
  }

 private:
  void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay);

  static std::uint64_t line_key(std::uint64_t address) {
    return address / config::kCacheLineBytes;
  }

  std::uint64_t access_count_;
  std::uint64_t read_count_;
  std::uint64_t write_count_;
  std::unordered_map<std::uint64_t, std::uint64_t> mem_;
};

}  // namespace ai_mem
