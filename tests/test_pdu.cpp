// Host-side C++17 unit tests for lilygo_tcall_relay/pdu_core.h
// Build & run:
//   clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test_pdu.cpp -o /tmp/test_pdu && /tmp/test_pdu

#include <cassert>
#include <iostream>
#include <string>

#include "../lilygo_tcall_relay/pdu_core.h"

int main() {
  // 1. Message-waiting DCS 0xC8 (GSM-7 voicemail) + SCTS +02:00 + standard GSM-7 vector "hellohello"
  {
    pdu_core::DecodedPdu d;
    std::string pdu =
        "00"
        "04"
        "0A910396000000"
        "00"
        "C8"
        "62214181015080"
        "0A"
        "E8329BFD4697D9EC37";
    assert(pdu_core::decodeDeliverPdu(pdu, d));
    assert(d.sender == "+3069000000");
    assert(d.text == "hellohello");
    assert(d.sentAt == "2026-12-14T18:10:05+02:00");
  }

  // 2. Negative timezone offset in SCTS (-05:00 = 0x0A)
  {
    std::string scts = pdu_core::decodeScts("6221412100000A", 0);
    assert(scts == "2026-12-14T12:00:00-05:00");
  }

  // 3. UCS-2 message-waiting DCS 0xE0 with UTF-16BE surrogate pair emoji (U+1F600 = D83D DE00)
  {
    pdu_core::DecodedPdu d;
    std::string pdu =
        "00"
        "04"
        "0A910396000000"
        "00"
        "E0"
        "62214181015080"
        "06"
        "0041D83DDE00";
    assert(pdu_core::decodeDeliverPdu(pdu, d));
    assert(d.text == std::string("A\xF0\x9F\x98\x80"));
  }

  // 4. UTF-8 -> UCS-2BE hex round-trip with Greek & emoji
  {
    std::string utf8 = std::string("Hi \xCE\x94 \xF0\x9F\x98\x80");
    std::string hex;
    int units = pdu_core::utf8ToUcs2BeHex(utf8, hex);
    assert(units == 7);
    assert(pdu_core::isPureUcs2Hex(hex));
    assert(pdu_core::decodeUcs2BeHex(hex) == utf8);
  }

  // 5. Validators (H2 SIM PIN, M2 USSD)
  assert(pdu_core::isValidSimPin("1234"));
  assert(pdu_core::isValidSimPin("12345678"));
  assert(!pdu_core::isValidSimPin("123"));
  assert(!pdu_core::isValidSimPin("123a"));
  assert(pdu_core::isValidUssdCode("*100#"));
  assert(pdu_core::isValidUssdCode("*123*1#"));
  assert(!pdu_core::isValidUssdCode(""));
  assert(!pdu_core::isValidUssdCode("*100#\"\r\nAT"));

  // 6. Malformed / truncated PDUs fail safely without UB or OOB reads
  {
    pdu_core::DecodedPdu d;
    assert(!pdu_core::decodeDeliverPdu("", d));
    assert(!pdu_core::decodeDeliverPdu("00040A", d));
    assert(!pdu_core::decodeDeliverPdu("FF040A9103960000000000622141810150800AE8", d));
  }

  std::cout << "All pdu_core host unit tests passed!\n";
  return 0;
}
