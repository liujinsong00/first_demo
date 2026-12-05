#include "modules/traffic_gen.hpp"

#include <array>
#include <iostream>

#include "config/hbm4_geometry.hpp"
#include "config/ucie_opcodes.hpp"

namespace ai_mem {

IssueResult TrafficGen::issue(
    ucie::Opcode opcode, std::uint64_t addr, std::uint32_t len, std::uint64_t data,
    const std::optional<std::array<std::uint8_t, tlm_types::kMaxBeBytes>>& byte_enable,
    std::optional<std::uint64_t> forced_txn_id, std::uint8_t priority,
    std::uint32_t stream_id) {
  tlm_types::MemRequest req;
  req.opcode = opcode;
  req.address = addr;
  req.length = len;
  req.data = data;
  req.txn_id = forced_txn_id.has_value() ? *forced_txn_id : next_txn_id_++;
  req.priority = priority;
  req.stream_id = stream_id;
  if (byte_enable.has_value()) {
    req.byte_enable_valid = true;
    req.byte_enable = *byte_enable;
  }
  // WRITE_WITH_BE without an explicit mask is a protocol error (UCIe IF rejects).

  tlm::tlm_generic_payload trans;
  sc_core::sc_time delay = sc_core::SC_ZERO_TIME;

  trans.set_command(opcode == ucie::Opcode::kRead ? tlm::TLM_READ_COMMAND
                                                  : tlm::TLM_WRITE_COMMAND);
  trans.set_address(addr);
  trans.set_data_ptr(reinterpret_cast<unsigned char*>(&req));
  trans.set_data_length(sizeof(req));
  trans.set_streaming_width(sizeof(req));
  trans.set_byte_enable_ptr(nullptr);
  trans.set_byte_enable_length(0);
  trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);

  std::cout << "[traffic_gen] issue " << ucie::OpcodeName(opcode)
            << " txn=" << req.txn_id << " addr=0x" << std::hex << addr << std::dec
            << " len=" << len << "\n";

  initiator_socket->b_transport(trans, delay);
  wait(delay);

  IssueResult result;
  result.ok = !trans.is_response_error() &&
              req.status == tlm_types::UcieStatus::kOk;
  result.status = req.status;
  result.txn_id = req.txn_id;
  result.data = req.data;
  result.delay = delay;
  history_.push_back(result);

  if (!result.ok) {
    std::cout << "[traffic_gen] FAIL txn=" << result.txn_id
              << " status=" << tlm_types::UcieStatusName(result.status) << "\n";
  } else {
    std::cout << "[traffic_gen] OK txn=" << result.txn_id;
    if (opcode == ucie::Opcode::kRead) {
      std::cout << " data=0x" << std::hex << result.data << std::dec;
    }
    std::cout << "\n";
  }
  return result;
}

void TrafficGen::run() {
  wait(sc_core::SC_ZERO_TIME);
  if (!auto_run_) {
    return;
  }

  const std::uint32_t line = config::kCacheLineBytes;
  const unsigned n = num_transactions_;

  for (unsigned i = 0; i < n; ++i) {
    const std::uint64_t addr =
        static_cast<std::uint64_t>(i) * line % config::kCapacityBytes;
    switch (i % 3) {
      case 0:
        issue(ucie::Opcode::kWrite, addr, line, 0xA5A5A5A500000000ULL | i);
        break;
      case 1:
        issue(ucie::Opcode::kRead, addr, line);
        break;
      default: {
        std::array<std::uint8_t, tlm_types::kMaxBeBytes> be{};
        be.fill(0xFF);
        issue(ucie::Opcode::kWriteWithBe, addr, line, 0xBEBEBEBE00000000ULL | i,
              be);
        break;
      }
    }
  }

  std::cout << "[traffic_gen] auto-run done (" << n << " transactions)\n";
  sc_core::sc_stop();
}

}  // namespace ai_mem
