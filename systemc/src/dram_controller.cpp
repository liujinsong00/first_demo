#include "modules/dram_controller.hpp"

#include <iostream>

namespace ai_mem {

DramController::AddressMap DramController::map_address(std::uint64_t address) {
  using namespace config;
  AddressMap m;
  const std::uint64_t line = address / kCacheLineBytes;
  m.channel = static_cast<std::uint32_t>(line % kNumChannels);
  m.pseudo_channel =
      static_cast<std::uint32_t>((line / kNumChannels) % kPseudoChannelsPerChannel);
  m.bank = static_cast<std::uint32_t>(
      (line / (kNumChannels * kPseudoChannelsPerChannel)) % kBanksPerPseudoChannel);
  m.sid = m.channel / kChannelsPerDie;
  m.row_col = line / (kNumChannels * kPseudoChannelsPerChannel * kBanksPerPseudoChannel);
  return m;
}

void DramController::b_transport(tlm::tlm_generic_payload& trans,
                                 sc_core::sc_time& delay) {
  auto* req = reinterpret_cast<tlm_types::MemRequest*>(trans.get_data_ptr());
  if (req == nullptr) {
    trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
    return;
  }

  const AddressMap map = map_address(req->address);
  std::cout << "[dram_ctrl] txn=" << req->txn_id << " ch=" << map.channel
            << " pc=" << map.pseudo_channel << " bank=" << map.bank
            << " sid=" << map.sid << "\n";

  // Placeholder scheduler delay (FR-FCFS / refresh / QoS come later).
  delay += sc_core::sc_time(10, sc_core::SC_NS);
  initiator_socket->b_transport(trans, delay);
}

}  // namespace ai_mem
