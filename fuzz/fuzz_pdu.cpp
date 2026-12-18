// LLVM libFuzzer harness for LILYGO T-Call ESP32 PDU / GSM-7 / UCS-2 / SCTS / validation core.
// Build & run on Linux/macOS:
//   clang++ -std=c++17 -O1 -g -fsanitize=fuzzer,address,undefined fuzz/fuzz_pdu.cpp -o /tmp/fuzz_pdu
//   /tmp/fuzz_pdu -max_total_time=15

#include <cstddef>
#include <cstdint>
#include <string>

#include "../lilygo_tcall_relay/pdu_core.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (!data || size == 0 || size > 4096) return 0;

  // 1. Hex-encoded bytes fed into SMS-DELIVER PDU decoder
  std::string hexPdu;
  hexPdu.reserve(size * 2);
  for (size_t i = 0; i < size; i++) {
    hexPdu += pdu_core::byteToHex(data[i]);
  }
  pdu_core::DecodedPdu decoded;
  pdu_core::decodeDeliverPdu(hexPdu, decoded);

  // 2. Arbitrary raw string fed directly into PDU decoder, UCS-2 hex decoder, and validators
  std::string raw(reinterpret_cast<const char*>(data), size);
  pdu_core::decodeDeliverPdu(raw, decoded);
  if (pdu_core::isPureUcs2Hex(raw)) {
    (void)pdu_core::decodeUcs2BeHex(raw);
  }
  (void)pdu_core::isValidSimPin(raw);
  (void)pdu_core::isValidUssdCode(raw);
  (void)pdu_core::decodeUssdReply(raw, static_cast<int>(data[0]));
  (void)pdu_core::isValidNodeId(raw);
  (void)pdu_core::isValidWsUrl(raw);
  (void)pdu_core::isValidHttpBase(raw);
  (void)pdu_core::isValidIpv4(raw);
  (void)pdu_core::isValidNtpHost(raw);
  (void)pdu_core::isValidNtpTz(raw);
  (void)pdu_core::isValidCustomCaPem(raw);

  // 3. UTF-8 -> UCS-2BE hex encoder, recipient BCD encoder, outbound PDU builder & helpers
  std::string ucs2Hex;
  (void)pdu_core::utf8ToUcs2BeHex(raw, ucs2Hex);
  uint8_t digits = 0, toa = 0;
  (void)pdu_core::encodeRecipientBcd(raw, digits, toa);
  (void)pdu_core::fnv1a32(raw.data(), raw.size());
  (void)pdu_core::maskPhoneForLog(raw);
  pdu_core::SubmitPduBatch batch;
  (void)pdu_core::buildSubmitPdus("+3069000000", raw, data[0], batch, 10);

  uint32_t seqOut = 0;
  std::string otaErr;
  (void)pdu_core::checkOtaHeaderAntiDowngrade(data, size, 20904, (data[0] & 1) != 0, (data[0] & 2) != 0, &seqOut, otaErr);

  return 0;
}
