#include "modules/traffic_gen.hpp"

#include <cstring>
#include <iostream>

#include "config/hbm4_geometry.hpp"
#include "config/ucie_opcodes.hpp"

namespace ai_mem {

void TrafficGen::issue(ucie::Opcode opcode, std::uint64_t addr, std::uint32_t len,
                       std::uint64_t data) {
  tlm_types::MemRequest req;
  req.opcode = opcode;
  req.address = addr;
  req.length = len;
  req.data = data;
  req.txn_id = next_txn_id_++;
  if (opcode == ucie::Opcode::kWriteWithBe) {
    req.byte_enable_valid = true;
    req.byte_enable.fill(0xFF);
  }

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

  if (trans.is_response_error()) {
    std::cout << "[traffic_gen] ERROR txn=" << req.txn_id << "\n";
  }
}

void TrafficGen::run() {
  wait(sc_core::SC_ZERO_TIME);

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
      default:
        issue(ucie::Opcode::kWriteWithBe, addr, line, 0xBEBEBEBE00000000ULL | i);
        break;
    }
  }

  std::cout << "[traffic_gen] done (" << n << " transactions)\n";
  sc_core::sc_stop();
}

}  // namespace ai_mem
