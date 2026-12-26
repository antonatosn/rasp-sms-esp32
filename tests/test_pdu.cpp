// Host-side C++17 unit & property tests for lilygo_tcall_relay/pdu_core.h
// Build & run (clang++ or g++):
//   clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all tests/test_pdu.cpp -o /tmp/test_pdu && /tmp/test_pdu

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "../lilygo_tcall_relay/pdu_core.h"

// R13: Always-on assertion macro (never compiled out under -DNDEBUG).
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) {                                                               \
      std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": "     \
                << #cond << "\n";                                                \
      std::abort();                                                              \
    }                                                                            \
  } while (0)

namespace {

// Independent SMS-SUBMIT parser to round-trip verify buildSubmitPdus() output.
std::string parseAndReassembleSubmitBatch(const pdu_core::SubmitPduBatch& batch,
                                          uint8_t expectedRef,
                                          bool expectedGsm7) {
  CHECK(batch.useGsm7 == expectedGsm7);
  CHECK(!batch.fullPdus.empty());
  CHECK(batch.fullPdus.size() == batch.tpduByteLens.size());
  CHECK(batch.fullPdus.size() <= 10);

  const size_t totalParts = batch.fullPdus.size();
  std::string out;

  for (size_t i = 0; i < totalParts; i++) {
    const std::string& full = batch.fullPdus[i];
    CHECK(full.size() >= 20 && (full.size() % 2) == 0);
    CHECK(full.compare(0, 2, "00") == 0); // SMSC len 0
    const int tpduBytes = static_cast<int>((full.size() - 2) / 2);
    CHECK(tpduBytes == batch.tpduByteLens[i]);

    size_t idx = 2;
    uint8_t firstOctet = pdu_core::hexByte(full, idx); idx += 2;
    CHECK(firstOctet == (totalParts > 1 ? 0x51 : 0x11));
    uint8_t mr = pdu_core::hexByte(full, idx); idx += 2;
    CHECK(mr == 0x00);

    uint8_t daDigits = pdu_core::hexByte(full, idx); idx += 2;
    CHECK(daDigits >= 1 && daDigits <= 20);
    idx += 2; // TOA
    size_t daHexLen = static_cast<size_t>((daDigits + 1) & ~1);
    idx += daHexLen;

    uint8_t pid = pdu_core::hexByte(full, idx); idx += 2;
    uint8_t dcs = pdu_core::hexByte(full, idx); idx += 2;
    uint8_t vp  = pdu_core::hexByte(full, idx); idx += 2;
    CHECK(pid == 0x00);
    CHECK(dcs == (expectedGsm7 ? 0x00 : 0x08));
    CHECK(vp == 0xAA);

    uint8_t udl = pdu_core::hexByte(full, idx); idx += 2;
    size_t udStart = idx;

    if (totalParts > 1) {
      CHECK(udStart + 12 <= full.size());
      CHECK(pdu_core::hexByte(full, udStart) == 0x05);
      CHECK(pdu_core::hexByte(full, udStart + 2) == 0x00);
      CHECK(pdu_core::hexByte(full, udStart + 4) == 0x03);
      CHECK(pdu_core::hexByte(full, udStart + 6) == expectedRef);
      CHECK(pdu_core::hexByte(full, udStart + 8) == static_cast<uint8_t>(totalParts));
      CHECK(pdu_core::hexByte(full, udStart + 10) == static_cast<uint8_t>(i + 1));
    }

    if (expectedGsm7) {
      int maxSeptets = (totalParts > 1) ? 160 : 160;
      CHECK(udl <= maxSeptets);
      int expectedUdBytes = (static_cast<int>(udl) * 7 + 7) / 8;
      CHECK(full.size() - udStart == static_cast<size_t>(expectedUdBytes) * 2);

      // Verify TS 23.038 §6.1.2.1.1 CR padding when 7 spare bits exist (udl % 8 == 7)
      // (Note: when totalParts > 1, UDH = 48 bits + 1 fill bit = 7 septets, so total bits = udl * 7)
      if ((udl % 8) == 7 && expectedUdBytes > 0) {
        uint8_t lastByte = pdu_core::hexByte(full, full.size() - 2);
        CHECK((lastByte >> 1) == 0x0D);
      }

      int skipSeptets = (totalParts > 1) ? 7 : 0;
      std::string partText;
      pdu_core::decodeGsm7Packed(full, udStart, static_cast<int>(udl), skipSeptets, false, partText);
      out += partText;
    } else {
      CHECK(udl <= 140);
      CHECK(full.size() - udStart == static_cast<size_t>(udl) * 2);
      size_t bodyStart = udStart + (totalParts > 1 ? 12 : 0);
      CHECK(((full.size() - bodyStart) % 4) == 0);
      // Verify no dangling high surrogate at end or lone low surrogate at start of a part
      if (full.size() > bodyStart) {
        uint16_t firstUnit = static_cast<uint16_t>(
            (static_cast<uint16_t>(pdu_core::hexByte(full, bodyStart)) << 8) |
            pdu_core::hexByte(full, bodyStart + 2));
        uint16_t lastUnit = static_cast<uint16_t>(
            (static_cast<uint16_t>(pdu_core::hexByte(full, full.size() - 4)) << 8) |
            pdu_core::hexByte(full, full.size() - 2));
        CHECK(!(firstUnit >= 0xDC00 && firstUnit <= 0xDFFF));
        CHECK(!(lastUnit >= 0xD800 && lastUnit <= 0xDBFF));
      }
      out += pdu_core::decodeUcs2BeHex(full.substr(bodyStart));
    }
  }
  return out;
}

void runPropertyTests() {
  // Build full GSM-7 character pool (all basic + all 10 extension chars)
  std::vector<std::string> gsm7Chars;
  for (int i = 0; i < 128; i++) {
    if (i == 0x1B) continue;
    std::string s;
    pdu_core::appendUtf8Codepoint(pdu_core::GSM7_BASIC_CP[i], s);
    gsm7Chars.push_back(s);
  }
  const uint32_t extCps[] = {0x000C, 0x005E, 0x007B, 0x007D, 0x005C,
                             0x005B, 0x007E, 0x005D, 0x007C, 0x20AC};
  std::vector<std::string> extChars;
  for (uint32_t cp : extCps) {
    std::string s;
    pdu_core::appendUtf8Codepoint(cp, s);
    extChars.push_back(s);
  }

  // Exact CR-padding & boundary sweep for GSM-7
  for (int len : {0, 1, 7, 8, 15, 16, 23, 152, 153, 154, 159, 160, 161, 306, 307, 1530}) {
    std::string msg(static_cast<size_t>(len), '7');
    pdu_core::SubmitPduBatch b;
    CHECK(pdu_core::buildSubmitPdus("+3069000000", msg, 0x5A, b));
    CHECK(parseAndReassembleSubmitBatch(b, 0x5A, true) == msg);
  }
  // Exact 1531 septets -> refused
  {
    pdu_core::SubmitPduBatch b;
    CHECK(!pdu_core::buildSubmitPdus("+3069000000", std::string(1531, 'A'), 0x5A, b));
  }

  std::mt19937 rng(0x2910C0DE);

  // 1,000 random GSM-7 texts (0..1600 chars, ~15% extension chars)
  for (int t = 0; t < 1000; t++) {
    size_t nChars = rng() % 1601;
    std::string msg;
    size_t septets = 0;
    for (size_t k = 0; k < nChars; k++) {
      if ((rng() % 100) < 15) {
        msg += extChars[rng() % extChars.size()];
        septets += 2;
      } else {
        msg += gsm7Chars[rng() % gsm7Chars.size()];
        septets += 1;
      }
    }
    uint8_t ref = static_cast<uint8_t>(rng() & 0xFF);
    pdu_core::SubmitPduBatch b;
    bool ok = pdu_core::buildSubmitPdus("+306912345678", msg, ref, b);
    if (septets <= 1520) {
      CHECK(ok);
      CHECK(parseAndReassembleSubmitBatch(b, ref, true) == msg);
    } else if (ok) {
      CHECK(parseAndReassembleSubmitBatch(b, ref, true) == msg);
    } else {
      CHECK(!b.error.empty());
    }
  }

  // UCS-2 pool (Greek lowercase, Cyrillic, CJK, emoji surrogate pairs, ASCII)
  const std::vector<std::string> ucs2Pool = {
      "a", "Z", "\xCE\xB1", "\xCE\xB2", "\xCE\xB3", "\xCF\x89", // Greek
      "\xD0\x94", "\xD0\xAF",                                   // Cyrillic
      "\xE4\xB8\xAD", "\xE6\x96\x87",                           // CJK
      "\xF0\x9F\x98\x80", "\xF0\x9F\x9A\x80", "\xF0\x9F\x87\xAC\xF0\x9F\x87\xB7" // Emojis
  };

  // Emoji boundary sweep around 66..71 and 133..136
  for (int prefixLen = 60; prefixLen <= 75; prefixLen++) {
    std::string msg;
    for (int i = 0; i < prefixLen; i++) msg += "\xCE\xB1";
    msg += "\xF0\x9F\x98\x80";
    msg += "\xCE\xB2";
    pdu_core::SubmitPduBatch b;
    CHECK(pdu_core::buildSubmitPdus("+3069000000", msg, 0x3C, b));
    CHECK(parseAndReassembleSubmitBatch(b, 0x3C, false) == msg);
  }

  // 1,000 random UCS-2 texts (1..700 symbols)
  for (int t = 0; t < 1000; t++) {
    size_t nSym = 1 + (rng() % 700);
    std::string msg = "\xCE\xB1"; // Guarantee UCS-2
    for (size_t k = 0; k < nSym; k++) {
      msg += ucs2Pool[rng() % ucs2Pool.size()];
    }
    uint8_t ref = static_cast<uint8_t>(rng() & 0xFF);
    pdu_core::SubmitPduBatch b;
    bool ok = pdu_core::buildSubmitPdus("+306912345678", msg, ref, b);
    if (ok) {
      CHECK(parseAndReassembleSubmitBatch(b, ref, false) == msg);
    } else {
      CHECK(!b.error.empty());
    }
  }
}

} // namespace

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
    CHECK(pdu_core::decodeDeliverPdu(pdu, d));
    CHECK(d.sender == "+3069000000");
    CHECK(d.text == "hellohello");
    CHECK(d.sentAt == "2026-12-14T18:10:05+02:00");
  }

  // 2. Negative timezone offset in SCTS (-05:00 = 0x0A)
  {
    std::string scts = pdu_core::decodeScts("6221412100000A", 0);
    CHECK(scts == "2026-12-14T12:00:00-05:00");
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
    CHECK(pdu_core::decodeDeliverPdu(pdu, d));
    CHECK(d.text == std::string("A\xF0\x9F\x98\x80"));
  }

  // 4. UTF-8 -> UCS-2BE hex round-trip with Greek & emoji
  {
    std::string utf8 = std::string("Hi \xCE\x94 \xF0\x9F\x98\x80");
    std::string hex;
    int units = pdu_core::utf8ToUcs2BeHex(utf8, hex);
    CHECK(units == 7);
    CHECK(pdu_core::isPureUcs2Hex(hex));
    CHECK(pdu_core::decodeUcs2BeHex(hex) == utf8);
  }

  // 5. Validators (H2 SIM PIN, M2 USSD)
  CHECK(pdu_core::isValidSimPin("1234"));
  CHECK(pdu_core::isValidSimPin("12345678"));
  CHECK(!pdu_core::isValidSimPin("123"));
  CHECK(!pdu_core::isValidSimPin("123a"));
  CHECK(pdu_core::isValidUssdCode("*100#"));
  CHECK(pdu_core::isValidUssdCode("*123*1#"));
  CHECK(!pdu_core::isValidUssdCode(""));
  CHECK(!pdu_core::isValidUssdCode("*100#\"\r\nAT"));

  // 6. N6, R6 & S3: Cell Broadcast / USSD DCS decoding (numeric replies on DCS 15 stay text;
  //    DCS 0x11 strips only valid lowercase ISO 639-1 prefixes and preserves unprefixed text)
  CHECK(!pdu_core::isUssdDcsUcs2(15));
  CHECK(pdu_core::isUssdDcsUcs2(72));    // 0x48 = general coding UCS-2
  CHECK(pdu_core::isUssdDcsUcs2(0x11));  // language-prefixed UCS-2
  CHECK(pdu_core::decodeUssdReply("1234", 15) == "1234");
  CHECK(pdu_core::decodeUssdReply("20241231", 15) == "20241231");
  CHECK(pdu_core::decodeUssdReply("Balance 12.50 EUR", 15) == "Balance 12.50 EUR");
  CHECK(pdu_core::decodeUssdReply("00420061006C", 72) == "Bal");
  CHECK(pdu_core::decodeUssdReply("0065006E004F004B", 0x11) == "OK");
  CHECK(pdu_core::decodeUssdReply("6537004F004B", 0x11) == "OK");                 // R6: TS 23.038 "en" packed
  CHECK(pdu_core::decodeUssdReply("6536004F004B", 0x11) == "OK");                 // R6: TS 23.038 "el" packed
  CHECK(pdu_core::decodeUssdReply("6537039100200042", 0x11) == "\xCE\x91 B");     // R6: packed + Greek Alpha
  CHECK(pdu_core::decodeUssdReply("0031003200330034", 0x11) == "1234");           // S3: unprefixed digits kept
  CHECK(pdu_core::decodeUssdReply("0048006900210021", 0x11) == "Hi!!");           // S3: mixed-case unprefixed kept
  CHECK(pdu_core::decodeUssdReply("00420061006C0061006E00630065", 0x11) == "Balance"); // S3: capitalized kept
  CHECK(pdu_core::decodeUssdReply("4F60597D", 0x11) == "\xE4\xBD\xA0\xE5\xA5\xBD");   // S3: CJK unprefixed kept
  CHECK(pdu_core::decodeUssdReply("004F004B", 0x11) == "OK");                     // S3: bare uppercase OK kept

  // 7. M10 / L10 / R8: Configuration validators (node_id, ws_url, http_base, IPv4, NTP, custom CA)
  CHECK(pdu_core::isValidNodeId("tcall-1"));
  CHECK(pdu_core::isValidNodeId("node_12345678901234")); // 19 chars -> 32-byte SSID
  CHECK(!pdu_core::isValidNodeId(""));
  CHECK(!pdu_core::isValidNodeId("node_123456789012345")); // 20 chars -> overflows 32-byte SSID
  CHECK(!pdu_core::isValidNodeId("bad id"));
  CHECK(!pdu_core::isValidNodeId("bad\r\nid"));
  CHECK(pdu_core::isValidWsUrl(""));
  CHECK(pdu_core::isValidWsUrl("wss://sms.example.com/api/esp32/ws"));
  CHECK(pdu_core::isValidWsUrl("ws://192.168.1.10:8000/ws"));
  CHECK(!pdu_core::isValidWsUrl("https://sms.example.com"));
  CHECK(!pdu_core::isValidWsUrl("wss://bad host/ws"));
  CHECK(pdu_core::isValidHttpBase(""));
  CHECK(pdu_core::isValidHttpBase("https://sms.example.com"));
  CHECK(!pdu_core::isValidHttpBase("ftp://sms.example.com"));
  CHECK(pdu_core::isValidIpv4(""));
  CHECK(pdu_core::isValidIpv4("1.1.1.1"));
  CHECK(pdu_core::isValidIpv4("192.168.4.1"));
  CHECK(pdu_core::isValidIpv4("255.255.255.0"));
  CHECK(!pdu_core::isValidIpv4("256.1.1.1"));
  CHECK(!pdu_core::isValidIpv4("1.2.3"));
  CHECK(!pdu_core::isValidIpv4("1.2.3.4.5"));
  CHECK(!pdu_core::isValidIpv4("1.2.3.4 "));
  CHECK(pdu_core::isValidNtpHost("pool.ntp.org"));
  CHECK(!pdu_core::isValidNtpHost("pool ntp.org"));
  CHECK(pdu_core::isValidNtpTz("EET-2EEST,M3.5.0/3,M10.5.0/4"));
  CHECK(!pdu_core::isValidNtpTz("UTC0\nBAD"));
  CHECK(pdu_core::isValidCustomCaPem(""));
  CHECK(pdu_core::isValidCustomCaPem("-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----"));
  CHECK(!pdu_core::isValidCustomCaPem("not a pem cert"));
  // R8: Max custom CA PEM size capped at 8192 bytes to fit 20 KB NVS partition safely
  {
    std::string hdr = "-----BEGIN CERTIFICATE-----\n";
    std::string ftr = "\n-----END CERTIFICATE-----";
    std::string okCa = hdr + std::string(pdu_core::MAX_CUSTOM_CA_PEM_BYTES - hdr.size() - ftr.size(), 'A') + ftr;
    std::string bigCa = hdr + std::string(pdu_core::MAX_CUSTOM_CA_PEM_BYTES - hdr.size() - ftr.size() + 1, 'A') + ftr;
    CHECK(pdu_core::isValidCustomCaPem(okCa));
    CHECK(!pdu_core::isValidCustomCaPem(bigCa));
  }

  // 8. I1 / M8 / R11: Outbound GSM-7 packing, multipart UDH+fill-bit, strict UTF-8, recipient length cap
  {
    // Standard 3GPP TS 23.038 vector: "hellohello" -> E8329BFD4697D9EC37
    pdu_core::SubmitPduBatch b;
    CHECK(pdu_core::buildSubmitPdus("+3069000000", "hellohello", 0x42, b));
    CHECK(b.useGsm7);
    CHECK(b.fullPdus.size() == 1);
    CHECK(b.fullPdus[0].find("E8329BFD4697D9EC37") != std::string::npos);

    // 7-char CR padding vector: "1234567" -> ends in 1A (0x0D << 1)
    CHECK(pdu_core::buildSubmitPdus("+3069000000", "1234567", 0x01, b));
    CHECK(b.useGsm7 && b.fullPdus.size() == 1);
    CHECK(b.fullPdus[0].substr(b.fullPdus[0].size() - 2) == "1A");

    // 160 ASCII fits in 1 GSM-7 part; 161 splits into 2 GSM-7 parts and round-trips
    std::string msg160(160, 'A');
    CHECK(pdu_core::buildSubmitPdus("+3069000000", msg160, 0x07, b));
    CHECK(b.useGsm7 && b.fullPdus.size() == 1);

    std::string msg161(161, 'B');
    CHECK(pdu_core::buildSubmitPdus("+3069000000", msg161, 0x07, b));
    CHECK(b.useGsm7 && b.fullPdus.size() == 2);
    CHECK(parseAndReassembleSubmitBatch(b, 0x07, true) == msg161);

    // GSM-7 extension char '€' right on septet 153 boundary (>160 total so multipart)
    std::string msgEuro = std::string(152, 'A') + std::string("\xE2\x82\xAC") + std::string(15, 'Z');
    CHECK(pdu_core::buildSubmitPdus("+3069000000", msgEuro, 0x11, b));
    CHECK(b.useGsm7 && b.fullPdus.size() == 2);
    CHECK(parseAndReassembleSubmitBatch(b, 0x11, true) == msgEuro);

    // Greek GSM-7 uppercase capitals stay GSM-7
    std::string greekCaps = std::string("\xCE\x94\xCE\xA6\xCE\x93\xCE\x9B\xCE\xA9"); // ΔΦΓΛΩ
    CHECK(pdu_core::buildSubmitPdus("+3069000000", greekCaps, 0x12, b));
    CHECK(b.useGsm7 && b.fullPdus.size() == 1);

    // M8: Emoji surrogate pair on UCS-2 part boundary (66 + 2 + 5 = 73 > 70 -> 2 parts)
    std::string msgEmoji;
    for (int i = 0; i < 66; i++) msgEmoji += "\xCE\xB1";
    msgEmoji += "\xF0\x9F\x98\x80";
    for (int i = 0; i < 5; i++) msgEmoji += "\xCE\xB2";
    CHECK(pdu_core::buildSubmitPdus("+3069000000", msgEmoji, 0x22, b));
    CHECK(!b.useGsm7 && b.fullPdus.size() == 2);
    CHECK(b.fullPdus[0].find("8A050003220201") != std::string::npos);
    CHECK(b.fullPdus[1].find("D83DDE0003B2") != std::string::npos);
    CHECK(parseAndReassembleSubmitBatch(b, 0x22, false) == msgEmoji);

    // M8: Length cap (> 10 parts rejected cleanly)
    CHECK(!pdu_core::buildSubmitPdus("+3069000000", std::string(2000, 'A'), 0x33, b));
    CHECK(!b.error.empty());

    // R11 (1): Invalid UTF-8 lone lead byte must NOT swallow the following ASCII character
    std::string badUtf8 = std::string("x\xC3", 2) + "Ay"; // 78 C3 41 79
    std::string badHex;
    CHECK(pdu_core::utf8ToUcs2BeHex(badUtf8, badHex) == 4);
    CHECK(badHex == "0078003F00410079"); // "x?Ay"
    CHECK(pdu_core::buildSubmitPdus("+3069000000", badUtf8, 0x44, b));
    CHECK(!b.useGsm7 && b.fullPdus.size() == 1);
    CHECK(parseAndReassembleSubmitBatch(b, 0x44, false) == "x?Ay");

    // Overlong 2-byte UTF-8 and lone continuation byte
    std::string overlong = std::string("\xC0\xAF", 2) + "Z";
    std::string overlongHex;
    CHECK(pdu_core::utf8ToUcs2BeHex(overlong, overlongHex) == 3);
    CHECK(overlongHex == "003F003F005A"); // "??Z"

    // R11 (2): Recipient BCD max 20 digits (3GPP TS 23.040 TP-DA limit)
    uint8_t digits = 0, toa = 0;
    CHECK(!pdu_core::encodeRecipientBcd("+12345678901234567890", digits, toa).empty() && digits == 20);
    CHECK(pdu_core::encodeRecipientBcd("+123456789012345678901", digits, toa).empty() && digits == 0);
    CHECK(!pdu_core::buildSubmitPdus("+1234567890123456789012", "hi", 0x01, b));
    CHECK(b.error == "Invalid recipient number");

    // R11 (3), S7 & R1: UTF-8-safe phone log masking & FNV-1a PDU hash (published test vectors)
    CHECK(pdu_core::maskPhoneForLog("+306912345678") == "+***5678");
    CHECK(pdu_core::maskPhoneForLog("6912345678") == "***5678");
    CHECK(pdu_core::maskPhoneForLog("+30 6912-3456") == "+***3456");
    CHECK(pdu_core::maskPhoneForLog("1314") == "1314");
    CHECK(pdu_core::maskPhoneForLog("COSMOTE") == "COSMOTE");
    CHECK(pdu_core::maskPhoneForLog("\xCE\xA3\xCE\xA6\xCE\xA9") == "\xCE\xA3\xCE\xA6\xCE\xA9"); // S7: Greek name kept
    CHECK(pdu_core::maskPhoneForLog("\xE2\x82\xAC\xE2\x82\xAC") == "\xE2\x82\xAC\xE2\x82\xAC"); // S7: Euro signs kept
    CHECK(pdu_core::maskPhoneForLog("") == "");
    CHECK(pdu_core::fnv1a32("", 0) == 0x811c9dc5UL);
    CHECK(pdu_core::fnv1a32("a", 1) == 0xe40c292cUL);
    CHECK(pdu_core::fnv1a32("foobar", 6) == 0xbf9cf968UL);
    CHECK(pdu_core::fnv1a32("ABC", 3) != pdu_core::fnv1a32("ABD", 3));
  }

  // 8b. Independent 3GPP TS 23.038 §6.2.1 table sanity check (guards against self-referential table bugs)
  {
    static const uint16_t kRefTs23038[128] = {
      0x0040,0x00A3,0x0024,0x00A5,0x00E8,0x00E9,0x00F9,0x00EC,0x00F2,0x00C7,0x000A,0x00D8,0x00F8,0x000D,0x00C5,0x00E5,
      0x0394,0x005F,0x03A6,0x0393,0x039B,0x03A9,0x03A0,0x03A8,0x03A3,0x0398,0x039E,0x001B,0x00C6,0x00E6,0x00DF,0x00C9,
      0x0020,0x0021,0x0022,0x0023,0x00A4,0x0025,0x0026,0x0027,0x0028,0x0029,0x002A,0x002B,0x002C,0x002D,0x002E,0x002F,
      0x0030,0x0031,0x0032,0x0033,0x0034,0x0035,0x0036,0x0037,0x0038,0x0039,0x003A,0x003B,0x003C,0x003D,0x003E,0x003F,
      0x00A1,0x0041,0x0042,0x0043,0x0044,0x0045,0x0046,0x0047,0x0048,0x0049,0x004A,0x004B,0x004C,0x004D,0x004E,0x004F,
      0x0050,0x0051,0x0052,0x0053,0x0054,0x0055,0x0056,0x0057,0x0058,0x0059,0x005A,0x00C4,0x00D6,0x00D1,0x00DC,0x00A7,
      0x00BF,0x0061,0x0062,0x0063,0x0064,0x0065,0x0066,0x0067,0x0068,0x0069,0x006A,0x006B,0x006C,0x006D,0x006E,0x006F,
      0x0070,0x0071,0x0072,0x0073,0x0074,0x0075,0x0076,0x0077,0x0078,0x0079,0x007A,0x00E4,0x00F6,0x00F1,0x00FC,0x00E0
    };
    for (int i = 0; i < 128; i++) {
      CHECK(pdu_core::GSM7_BASIC_CP[i] == kRefTs23038[i]);
    }
  }

  // 9. Malformed / truncated PDUs fail safely without UB or OOB reads
  {
    pdu_core::DecodedPdu d;
    CHECK(!pdu_core::decodeDeliverPdu("", d));
    CHECK(!pdu_core::decodeDeliverPdu("00040A", d));
    CHECK(!pdu_core::decodeDeliverPdu("FF040A9103960000000000622141810150800AE8", d));
  }

  // 10. U5 & U6: NVS entry estimator and OTA anti-downgrade header descriptor checks
  {
    CHECK(pdu_core::estimateNvsStringEntries(0) == 2);
    CHECK(pdu_core::estimateNvsStringEntries(31) == 2);
    CHECK(pdu_core::estimateNvsStringEntries(32) == 3);

    std::vector<uint8_t> img(pdu_core::kOtaHeaderCheckBytes, 0);
    img[0] = 0xE9;
    std::string err;
    uint32_t incSeq = 999;

    // Missing magic: refused when requireDesc=true, allowed with allowDowngrade=true or requireDesc=false
    CHECK(!pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, true, false, &incSeq, err));
    CHECK(err.find("missing anti-downgrade") != std::string::npos);
    CHECK(pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, true, true, &incSeq, err));
    CHECK(pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, false, false, &incSeq, err));

    // Write valid TCV1 descriptor at 0x120
    auto writeDesc = [&](uint32_t seq) {
      pdu_core::OtaVersionDesc d{};
      d.magic = pdu_core::kOtaCustomDescMagic;
      d.fw_seq = seq;
      d.min_seq = seq;
      std::memcpy(img.data() + pdu_core::kOtaCustomDescOffset, &d, sizeof(d));
    };

    // Upgrade (20905 >= 20904) and same-version reinstall (20904 == 20904) pass
    writeDesc(20905);
    CHECK(pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, true, false, &incSeq, err));
    CHECK(incSeq == 20905);
    writeDesc(20904);
    CHECK(pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, true, false, &incSeq, err));
    CHECK(incSeq == 20904);

    // Downgrade (20903 < 20904) rejected unless allowDowngrade=true
    writeDesc(20903);
    CHECK(!pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, true, false, &incSeq, err));
    CHECK(err.find("downgrade rejected") != std::string::npos);
    CHECK(pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, true, true, &incSeq, err));

    // Truncated buffer or bad ESP32 magic byte always rejected
    CHECK(!pdu_core::checkOtaHeaderAntiDowngrade(img.data(), 100, 20904, true, true, &incSeq, err));
    img[0] = 0x00;
    CHECK(!pdu_core::checkOtaHeaderAntiDowngrade(img.data(), img.size(), 20904, false, true, &incSeq, err));
  }

  // 11. v2.9.8 / v2.9.9: IP5306 PMU mode validator, Y2 no-battery probe, Y4 dwell hysteresis & Home PLMN
  {
    CHECK(pdu_core::isValidPmuMode("auto"));
    CHECK(pdu_core::isValidPmuMode("no_battery"));
    CHECK(pdu_core::isValidPmuMode("ups_100"));
    CHECK(pdu_core::isValidPmuMode("ups_80"));
    CHECK(pdu_core::isValidPmuMode("ups_80_cold_reset"));
    CHECK(!pdu_core::isValidPmuMode(""));
    CHECK(!pdu_core::isValidPmuMode("AUTO"));
    CHECK(!pdu_core::isValidPmuMode("ups_50"));

    // Y2: Floating empty connector collapses >=600 mV from >=4100 mV with R4=0xF0 -> no battery
    CHECK(pdu_core::isIp5306FloatingNoBattery(4266, 2920, 0xF2) == true);
    // Deeply discharged real LiPo (<3350 mV at rest, did not float at >=4100 mV) -> BATTERY PRESENT (never starved!)
    CHECK(pdu_core::isIp5306FloatingNoBattery(3450, 3150, 0xF0) == false);
    CHECK(pdu_core::isIp5306FloatingNoBattery(3200, 3180, 0xF0) == false);
    // Charged real LiPo stays steady when charger pauses -> BATTERY PRESENT
    CHECK(pdu_core::isIp5306FloatingNoBattery(4219, 4216, 0x00) == false);
    // High reading with small sag -> BATTERY PRESENT
    CHECK(pdu_core::isIp5306FloatingNoBattery(4150, 3900, 0xF0) == false);

    // Non-cap mode always enables charger
    CHECK(pdu_core::ip5306NextChargerState(false, 4250, false) == true);
    CHECK(pdu_core::ip5306NextChargerState(true, 4250, false) == true);

    // 80% cap hysteresis (after min dwell): stop >=4020, hold 3921..4019, resume <=3920
    CHECK(pdu_core::ip5306NextChargerState(true, 4020, true) == false);
    CHECK(pdu_core::ip5306NextChargerState(true, 4150, true) == false);
    CHECK(pdu_core::ip5306NextChargerState(false, 4000, true) == false);
    CHECK(pdu_core::ip5306NextChargerState(false, 3921, true) == false);
    CHECK(pdu_core::ip5306NextChargerState(true, 3921, true) == true);
    CHECK(pdu_core::ip5306NextChargerState(true, 4019, true) == true);
    CHECK(pdu_core::ip5306NextChargerState(false, 3920, true) == true);
    CHECK(pdu_core::ip5306NextChargerState(false, 3600, true) == true);

    // Y4: Min dwell suppresses chatter within 10m, except immediate safety cutoff >=4120 mV resting OCV
    CHECK(pdu_core::ip5306NextChargerState(false, 3900, true, 5000UL, 600000UL) == false);
    CHECK(pdu_core::ip5306NextChargerState(true, 4050, true, 5000UL, 600000UL) == true);
    CHECK(pdu_core::ip5306NextChargerState(true, 4120, true, 5000UL, 600000UL) == false);

    // v2.9.14 (AB1 & AB2): Every under-charge reading >=4020 mV (post-dwell) or >=4120 mV (during dwell),
    // including normal ~4.20 V CV charging (>=4180 mV), goes through the 30s-throttled resting-OCV check.
    using CapAct = pdu_core::Ip5306Cap80ChargeAction;
    CHECK(pdu_core::ip5306Cap80ChargeAction(4140, 5000UL, 600000UL, 30000UL, 30000UL) == CapAct::MeasureOcv);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4140, 5000UL, 600000UL, 10000UL, 30000UL) == CapAct::KeepCharging);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4050, 5000UL, 600000UL, 30000UL, 30000UL) == CapAct::KeepCharging);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4050, 600000UL, 600000UL, 30000UL, 30000UL) == CapAct::MeasureOcv);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4050, 600000UL, 600000UL, 5000UL, 30000UL) == CapAct::KeepCharging);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4019, 600000UL, 600000UL, 30000UL, 30000UL) == CapAct::KeepCharging);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4180, 5000UL, 600000UL, 30000UL, 30000UL) == CapAct::MeasureOcv);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4200, 600000UL, 600000UL, 30000UL, 30000UL) == CapAct::MeasureOcv);
    CHECK(pdu_core::ip5306Cap80ChargeAction(4200, 600000UL, 600000UL, 10000UL, 30000UL) == CapAct::KeepCharging);

    // v2.9.14 (AB2): Unplugged-while-charging collapse detection during 250ms resting-OCV pause
    CHECK(pdu_core::isIp5306Cap80OcvDropUnplugged(3160) == true);
    CHECK(pdu_core::isIp5306Cap80OcvDropUnplugged(3349) == true);
    CHECK(pdu_core::isIp5306Cap80OcvDropUnplugged(3350) == false);
    CHECK(pdu_core::isIp5306Cap80OcvDropUnplugged(3950) == false);

    // v2.9.14 (AA4 & AB3): Detect already-lowered 00/00 CHG_CTL0/CHG_CTL2 bits & restore IP5306 reset bits (10/01) preserving upper bits
    CHECK(pdu_core::isIp5306ChgRegsAlreadyLowered(0x20U, 0x00U) == true);
    CHECK(pdu_core::isIp5306ChgRegsAlreadyLowered(0xFCU, 0xA4U) == true);
    CHECK(pdu_core::isIp5306ChgRegsAlreadyLowered(0x21U, 0x00U) == false);
    CHECK(pdu_core::isIp5306ChgRegsAlreadyLowered(0x20U, 0x02U) == false);
    uint8_t defC0 = 0, defC2 = 0;
    pdu_core::ip5306ApplyDefaultChgBits(0xACU, 0x54U, defC0, defC2);
    CHECK(defC0 == 0xAEU);
    CHECK(defC2 == 0x55U);

    // v2.9.13 (AA3): Wrap-safe elapsed helper & post-OTA modem rollback clock reset on cooldown resume
    CHECK(pdu_core::elapsedMsSafe(1000UL, 0UL) == 0UL);
    CHECK(pdu_core::elapsedMsSafe(300000UL, 310000UL) == 0UL); // start updated later in same loop pass
    CHECK(pdu_core::elapsedMsSafe(310000UL, 310000UL) == 0UL);
    CHECK(pdu_core::elapsedMsSafe(550000UL, 310000UL) == 240000UL);
    CHECK(pdu_core::elapsedMsSafe(100UL, 0xFFFFFF9CUL) == 200UL); // millis() wrap-around
    CHECK(pdu_core::isOtaModemRollbackDue(500000UL, 1000UL, true, 240000UL) == false);   // paused during cooldown
    CHECK(pdu_core::isOtaModemRollbackDue(310000UL, 310000UL, false, 240000UL) == false); // freshly resumed past 4m total uptime
    CHECK(pdu_core::isOtaModemRollbackDue(549999UL, 310000UL, false, 240000UL) == false);
    CHECK(pdu_core::isOtaModemRollbackDue(550000UL, 310000UL, false, 240000UL) == true);  // full 4m elapsed since resume

    // v2.9.12 (Z2): SIM EF_AD MNC length parser & 2-/3-digit Home PLMN extraction
    CHECK(pdu_core::parseSimMncLengthFromEfAd("+CRSM: 144,0,\"00000002\"\r\nOK\r\n") == 2);
    CHECK(pdu_core::parseSimMncLengthFromEfAd("+CRSM: 144,0,\"00000103\"\r\nOK\r\n") == 3);
    CHECK(pdu_core::parseSimMncLengthFromEfAd("+CRSM: 144,0,\"000000\"\r\nOK\r\n") == 0);
    CHECK(pdu_core::parseSimMncLengthFromEfAd("+CRSM: 105,130,\"\"\r\nOK\r\n") == 0);
    CHECK(pdu_core::parseSimMncLengthFromEfAd("+CRSM: 144,0,\"00000004\"\r\nOK\r\n") == 0);

    CHECK(pdu_core::extractHomePlmn("202050000000102", 2) == "20205");
    CHECK(pdu_core::extractHomePlmn("310410123456789", 3) == "310410");
    CHECK(pdu_core::extractHomePlmn("202050000000102", 0).empty()); // Unknown MNC length -> never guess
    CHECK(pdu_core::extractHomePlmn("20205", 2).empty());
    CHECK(pdu_core::extractHomePlmn("20205000000010A", 2).empty());

    // v2.9.11 / v2.9.12 (Z2): Modem cooldown clamping & AT+COPS? mode parser (any non-0 mode needs restore)
    CHECK(pdu_core::clampModemCooldownSec(0) == 0U);
    CHECK(pdu_core::clampModemCooldownSec(-5) == 300U);
    CHECK(pdu_core::clampModemCooldownSec(10) == 30U);
    CHECK(pdu_core::clampModemCooldownSec(300) == 300U);
    CHECK(pdu_core::clampModemCooldownSec(9999) == 1800U);

    CHECK(pdu_core::parseCopsMode("+COPS: 0\r\nOK\r\n") == 0);
    CHECK(pdu_core::parseCopsMode("+COPS: 0,0,\"vodafone\"\r\nOK\r\n") == 0);
    CHECK(pdu_core::parseCopsMode("+COPS: 1\r\nOK\r\n") == 1);
    CHECK(pdu_core::parseCopsMode("+COPS: 1,2,\"00101\"\r\nOK\r\n") == 1);
    CHECK(pdu_core::parseCopsMode("+COPS: 2\r\nOK\r\n") == 2);
    CHECK(pdu_core::parseCopsMode("+COPS: 4,2,\"20205\"\r\nOK\r\n") == 4);
    CHECK(pdu_core::parseCopsMode("+COPS: 99\r\n") == -1);
    CHECK(pdu_core::parseCopsMode("ERROR\r\n") == -1);

    CHECK(pdu_core::isCopsModeNonAuto("+COPS: 0\r\nOK\r\n") == false);
    CHECK(pdu_core::isCopsModeNonAuto("+COPS: 0,0,\"vodafone\"\r\nOK\r\n") == false);
    CHECK(pdu_core::isCopsModeNonAuto("+COPS: 1\r\nOK\r\n") == true);
    CHECK(pdu_core::isCopsModeNonAuto("+COPS: 1,2,\"20205\"\r\nOK\r\n") == true);
    CHECK(pdu_core::isCopsModeNonAuto("+COPS: 2\r\nOK\r\n") == true);
    CHECK(pdu_core::isCopsModeNonAuto("+COPS: 4,2,\"20205\"\r\nOK\r\n") == true);
    CHECK(pdu_core::isCopsModeNonAuto("ERROR\r\n") == false);
  }

  // 12. R13: Property-based round-trip suite (2,000+ random GSM-7 & UCS-2 texts + boundary sweeps)
  runPropertyTests();

  std::cout << "All pdu_core host unit & property tests passed!\n";
  return 0;
}
