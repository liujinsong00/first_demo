#include "modules/ucie_mem_if.hpp"

#include <iostream>

namespace ai_mem {

void UcieMemIf::report(std::ostream& os) const {
  os << "[ucie_mem_if] credits=" << request_credits_ << "/" << max_credits_
     << " outstanding=" << outstanding_.size() << " peak=" << outstanding_peak_
     << " accepted=" << accepted_ << " rejected=" << rejected_
     << " completed=" << completed_
     << " credits_acq=" << credits_acquired_
     << " credits_rel=" << credits_released_ << "\n";
}

bool UcieMemIf::acquire_credit() {
  if (request_credits_ == 0) {
    return false;
  }
  --request_credits_;
  ++credits_acquired_;
  return true;
}

void UcieMemIf::release_credit() {
  if (request_credits_ < max_credits_) {
    ++request_credits_;
    ++credits_released_;
  }
}

bool UcieMemIf::track_outstanding(std::uint64_t txn_id) {
  if (txn_id == 0) {
    return false;
  }
  if (outstanding_.count(txn_id) != 0) {
    return false;
  }
  if (outstanding_.size() >= ucie::kMaxOutstanding) {
    return false;
  }
  outstanding_.insert(txn_id);
  if (outstanding_.size() > outstanding_peak_) {
    outstanding_peak_ = outstanding_.size();
  }
  return true;
}

void UcieMemIf::untrack_outstanding(std::uint64_t txn_id) {
  outstanding_.erase(txn_id);
}

tlm_types::UcieStatus UcieMemIf::decode_and_validate(
    const tlm_types::MemRequest& req) const {
  if (req.txn_id == 0) {
    return tlm_types::UcieStatus::kBadTxnId;
  }

  // Alignment check (currently 1 B; keep hook for stricter UCIe packing).
  if (ucie::kAddressAlignBytes > 1 &&
      (req.address % ucie::kAddressAlignBytes) != 0) {
    return tlm_types::UcieStatus::kBadAlign;
  }

  if (req.length < ucie::kMinPayloadBytes ||
      req.length > ucie::kMaxPayloadBytes) {
    return tlm_types::UcieStatus::kBadLength;
  }

  switch (req.opcode) {
    case ucie::Opcode::kRead:
      return tlm_types::UcieStatus::kOk;

    case ucie::Opcode::kWrite:
      return tlm_types::UcieStatus::kOk;

    case ucie::Opcode::kWriteWithBe: {
      if (!req.byte_enable_valid) {
        return tlm_types::UcieStatus::kBadByteEnable;
      }
      if (req.length > req.byte_enable.size()) {
        return tlm_types::UcieStatus::kBadByteEnable;
      }
      // At least one enabled byte; all BE entries for the transfer must be 0 or 0xFF
      // (byte-granular enable mask for v1).
      bool any = false;
      for (std::uint32_t i = 0; i < req.length; ++i) {
        const auto be = req.byte_enable[i];
        if (be != 0x00 && be != 0xFF) {
          return tlm_types::UcieStatus::kBadByteEnable;
        }
        if (be == 0xFF) {
          any = true;
        }
      }
      if (!any) {
        return tlm_types::UcieStatus::kBadByteEnable;
      }
      return tlm_types::UcieStatus::kOk;
    }

    case ucie::Opcode::kReserved:
      return tlm_types::UcieStatus::kBadOpcode;

    default:
      if (ucie::IsCustomOpcode(req.opcode)) {
        // Custom path is validated as "ok to dispatch"; handler may still reject.
        return tlm_types::UcieStatus::kOk;
      }
      return tlm_types::UcieStatus::kBadOpcode;
  }
}

bool UcieMemIf::dispatch_custom(tlm_types::MemRequest& req,
                                sc_core::sc_time& delay) {
  if (!custom_handler_) {
    req.status = tlm_types::UcieStatus::kCustomUnhandled;
    return false;
  }
  return custom_handler_(req, delay);
}

void UcieMemIf::b_transport(tlm::tlm_generic_payload& trans,
                            sc_core::sc_time& delay) {
  auto* req = reinterpret_cast<tlm_types::MemRequest*>(trans.get_data_ptr());
  if (req == nullptr ||
      trans.get_data_length() < sizeof(tlm_types::MemRequest)) {
    trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
    return;
  }

  req->status = tlm_types::UcieStatus::kIncomplete;

  const tlm_types::UcieStatus check = decode_and_validate(*req);
  if (check != tlm_types::UcieStatus::kOk) {
    ++rejected_;
    req->status = check;
    std::cout << "[ucie_mem_if] REJECT " << ucie::OpcodeName(req->opcode)
              << " txn=" << req->txn_id << " reason="
              << tlm_types::UcieStatusName(check) << "\n";
    trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
    return;
  }

  if (!acquire_credit()) {
    ++rejected_;
    req->status = tlm_types::UcieStatus::kNoCredit;
    std::cout << "[ucie_mem_if] REJECT txn=" << req->txn_id
              << " reason=NO_CREDIT\n";
    trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
    return;
  }

  if (!track_outstanding(req->txn_id)) {
    release_credit();
    ++rejected_;
    req->status = tlm_types::UcieStatus::kDuplicateTxn;
    std::cout << "[ucie_mem_if] REJECT txn=" << req->txn_id
              << " reason=DUPLICATE_TXN\n";
    trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
    return;
  }

  ++accepted_;
  delay += sc_core::sc_time(ucie::kCmdEncodeNs, sc_core::SC_NS);

  std::cout << "[ucie_mem_if] ACCEPT " << ucie::OpcodeName(req->opcode)
            << " txn=" << req->txn_id << " addr=0x" << std::hex << req->address
            << std::dec << " len=" << req->length
            << " credits_left=" << request_credits_ << "\n";

  bool ok = true;
  if (ucie::IsCustomOpcode(req->opcode)) {
    ok = dispatch_custom(*req, delay);
    if (!ok && req->status == tlm_types::UcieStatus::kIncomplete) {
      req->status = tlm_types::UcieStatus::kCustomUnhandled;
    }
    if (!ok) {
      untrack_outstanding(req->txn_id);
      release_credit();
      ++rejected_;
      std::cout << "[ucie_mem_if] CUSTOM_FAIL txn=" << req->txn_id << " reason="
                << tlm_types::UcieStatusName(req->status) << "\n";
      trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
      return;
    }
  } else {
    initiator_socket->b_transport(trans, delay);
    if (trans.is_response_error()) {
      ok = false;
      req->status = tlm_types::UcieStatus::kDownstreamError;
    } else {
      req->status = tlm_types::UcieStatus::kOk;
    }
  }

  delay += sc_core::sc_time(ucie::kRspDecodeNs, sc_core::SC_NS);

  untrack_outstanding(req->txn_id);
  release_credit();
  ++completed_;

  if (!ok) {
    std::cout << "[ucie_mem_if] DOWNSTREAM_ERR txn=" << req->txn_id << "\n";
    trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
    return;
  }

  trans.set_response_status(tlm::TLM_OK_RESPONSE);
}

}  // namespace ai_mem
