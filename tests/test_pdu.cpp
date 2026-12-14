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

  // 8. I1 & M8: Outbound GSM-7 packing, multipart UDH+fill-bit round-trip, extension/surrogate boundary safety & 10-part cap
  {
    // Standard 3GPP TS 23.038 vector: "hellohello" -> E8329BFD4697D9EC37
    pdu_core::SubmitPduBatch b;
    assert(pdu_core::buildSubmitPdus("+3069000000", "hellohello", 0x42, b));
    assert(b.useGsm7);
    assert(b.fullPdus.size() == 1);
    assert(b.fullPdus[0].find("E8329BFD4697D9EC37") != std::string::npos);

    // 160 ASCII fits in 1 GSM-7 part; 161 splits into 2 GSM-7 parts and round-trips through decodeGsm7Packed
    std::string msg160(160, 'A');
    assert(pdu_core::buildSubmitPdus("+3069000000", msg160, 0x07, b));
    assert(b.useGsm7 && b.fullPdus.size() == 1);

    std::string msg161(161, 'B');
    assert(pdu_core::buildSubmitPdus("+3069000000", msg161, 0x07, b));
    assert(b.useGsm7 && b.fullPdus.size() == 2);
    // Reconstruct both GSM-7 parts from their UDH+payload using decodeGsm7Packed (skip 7 septets for 6-byte UDH)
    std::string reassembled;
    for (const auto& full : b.fullPdus) {
      size_t udhPos = full.find("0500030702");
      assert(udhPos != std::string::npos);
      uint8_t udl = pdu_core::hexByte(full, udhPos - 2);
      pdu_core::decodeGsm7Packed(full, udhPos, static_cast<int>(udl), 7, false, reassembled);
    }
    assert(reassembled == msg161);

    // GSM-7 extension char '€' (2 septets: 0x1B 0x65) right on septet 153 boundary (>160 total so multipart)
    // must NOT split 0x1B and 0x65 across parts (part 1 holds 152 septets, part 2 starts with '€')
    std::string msgEuro = std::string(152, 'A') + std::string("\xE2\x82\xAC") + std::string(15, 'Z');
    assert(pdu_core::buildSubmitPdus("+3069000000", msgEuro, 0x11, b));
    assert(b.useGsm7 && b.fullPdus.size() == 2);
    std::string reassembledEuro;
    for (const auto& full : b.fullPdus) {
      size_t udhPos = full.find("0500031102");
      assert(udhPos != std::string::npos);
      uint8_t udl = pdu_core::hexByte(full, udhPos - 2);
      pdu_core::decodeGsm7Packed(full, udhPos, static_cast<int>(udl), 7, false, reassembledEuro);
    }
    assert(reassembledEuro == msgEuro);

    // Greek GSM-7 uppercase capitals stay GSM-7; lowercase Greek falls back to UCS-2
    std::string greekCaps = std::string("\xCE\x94\xCE\xA6\xCE\x93\xCE\x9B\xCE\xA9"); // ΔΦΓΛΩ
    assert(pdu_core::buildSubmitPdus("+3069000000", greekCaps, 0x12, b));
    assert(b.useGsm7 && b.fullPdus.size() == 1);

    // M8: Emoji surrogate pair on UCS-2 part boundary (66 UCS-2 units + emoji + 5 units = 73 > 70 -> 2 parts)
    // must NOT split high/low surrogate across part 1 (66 units) and part 2 (starts with D83D DE00)
    std::string msgEmoji;
    for (int i = 0; i < 66; i++) msgEmoji += "\xCE\xB1"; // lowercase alpha -> forces UCS-2
    msgEmoji += "\xF0\x9F\x98\x80";                      // 😀 (D83D DE00 = 2 UTF-16 units)
    for (int i = 0; i < 5; i++) msgEmoji += "\xCE\xB2";  // 5 betas -> total 73 > 70
    assert(pdu_core::buildSubmitPdus("+3069000000", msgEmoji, 0x22, b));
    assert(!b.useGsm7 && b.fullPdus.size() == 2);
    // Part 1 ends cleanly at 66 units (UDL = 6 + 132 = 138 = 0x8A), Part 2 contains D83DDE00 intact
    assert(b.fullPdus[0].find("8A050003220201") != std::string::npos);
    assert(b.fullPdus[1].find("D83DDE0003B2") != std::string::npos);

    // M8: Length cap (> 10 parts rejected cleanly)
    std::string huge(2000, 'A');
    assert(!pdu_core::buildSubmitPdus("+3069000000", huge, 0x33, b));
    assert(!b.error.empty());
  }

  // 9. Malformed / truncated PDUs fail safely without UB or OOB reads
  {
    pdu_core::DecodedPdu d;
    assert(!pdu_core::decodeDeliverPdu("", d));
    assert(!pdu_core::decodeDeliverPdu("00040A", d));
    assert(!pdu_core::decodeDeliverPdu("FF040A9103960000000000622141810150800AE8", d));
  }

  std::cout << "All pdu_core host unit tests passed!\n";
  return 0;
}
