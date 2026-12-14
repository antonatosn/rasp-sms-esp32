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

  // 6. N6: Cell Broadcast / USSD DCS decoding (numeric replies on GSM-7 DCS 15 must NOT become UCS-2!)
  assert(!pdu_core::isUssdDcsUcs2(15));
  assert(pdu_core::isUssdDcsUcs2(72));    // 0x48 = general coding UCS-2
  assert(pdu_core::isUssdDcsUcs2(0x11));  // language-prefixed UCS-2
  assert(pdu_core::decodeUssdReply("1234", 15) == "1234");
  assert(pdu_core::decodeUssdReply("20241231", 15) == "20241231");
  assert(pdu_core::decodeUssdReply("Balance 12.50 EUR", 15) == "Balance 12.50 EUR");
  assert(pdu_core::decodeUssdReply("00420061006C", 72) == "Bal");
  assert(pdu_core::decodeUssdReply("0065006E004F004B", 0x11) == "OK");

  // 7. M10 / L10: Configuration validators (node_id, ws_url, http_base, IPv4, NTP, custom CA)
  assert(pdu_core::isValidNodeId("tcall-1"));
  assert(pdu_core::isValidNodeId("node_12345678901234")); // 19 chars -> 32-byte SSID
  assert(!pdu_core::isValidNodeId(""));
  assert(!pdu_core::isValidNodeId("node_123456789012345")); // 20 chars -> overflows 32-byte SSID
  assert(!pdu_core::isValidNodeId("bad id"));
  assert(!pdu_core::isValidNodeId("bad\r\nid"));
  assert(pdu_core::isValidWsUrl(""));
  assert(pdu_core::isValidWsUrl("wss://sms.example.com/api/esp32/ws"));
  assert(pdu_core::isValidWsUrl("ws://192.168.1.10:8000/ws"));
  assert(!pdu_core::isValidWsUrl("https://sms.example.com"));
  assert(!pdu_core::isValidWsUrl("wss://bad host/ws"));
  assert(pdu_core::isValidHttpBase(""));
  assert(pdu_core::isValidHttpBase("https://sms.example.com"));
  assert(!pdu_core::isValidHttpBase("ftp://sms.example.com"));
  assert(pdu_core::isValidIpv4(""));
  assert(pdu_core::isValidIpv4("1.1.1.1"));
  assert(pdu_core::isValidIpv4("192.168.4.1"));
  assert(pdu_core::isValidIpv4("255.255.255.0"));
  assert(!pdu_core::isValidIpv4("256.1.1.1"));
  assert(!pdu_core::isValidIpv4("1.2.3"));
  assert(!pdu_core::isValidIpv4("1.2.3.4.5"));
  assert(!pdu_core::isValidIpv4("1.2.3.4 "));
  assert(pdu_core::isValidNtpHost("pool.ntp.org"));
  assert(!pdu_core::isValidNtpHost("pool ntp.org"));
  assert(pdu_core::isValidNtpTz("EET-2EEST,M3.5.0/3,M10.5.0/4"));
  assert(!pdu_core::isValidNtpTz("UTC0\nBAD"));
  assert(pdu_core::isValidCustomCaPem(""));
  assert(pdu_core::isValidCustomCaPem("-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----"));
  assert(!pdu_core::isValidCustomCaPem("not a pem cert"));
  assert(!pdu_core::isValidCustomCaPem(std::string(20000, 'A')));

  // 8. Malformed / truncated PDUs fail safely without UB or OOB reads
  {
    pdu_core::DecodedPdu d;
    assert(!pdu_core::decodeDeliverPdu("", d));
    assert(!pdu_core::decodeDeliverPdu("00040A", d));
    assert(!pdu_core::decodeDeliverPdu("FF040A9103960000000000622141810150800AE8", d));
  }

  std::cout << "All pdu_core host unit tests passed!\n";
  return 0;
}
