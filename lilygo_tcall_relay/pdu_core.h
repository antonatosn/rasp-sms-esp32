#pragma once

// Pure C++17 SMS PDU / GSM-7 / UCS-2 / SCTS / DCS / validation core.
// Zero Arduino dependencies so it compiles identically on ESP32 and host unit/libFuzzer tests.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace pdu_core {

enum SmsAlphabet : uint8_t {
  ALPHA_GSM7 = 0,
  ALPHA_8BIT = 1,
  ALPHA_UCS2 = 2,
};

enum SmsDeliveryResult : uint8_t {
  SMS_DELIVERED = 0,
  SMS_REJECTED = 1,
  SMS_UNREACHABLE = 2,
};

struct DecodedPdu {
  std::string sender;
  std::string text;
  std::string udh;
  std::string smsc;
  std::string sentAt;
  uint8_t     dcs = 0;
  bool        compressedDcs = false;
};

inline int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return 0;
}

inline uint8_t hexByte(const std::string& s, size_t pos) {
  if (pos + 1 >= s.size()) return 0;
  return static_cast<uint8_t>((hexVal(s[pos]) << 4) | hexVal(s[pos + 1]));
}

inline std::string byteToHex(uint8_t b) {
  static const char kHex[] = "0123456789ABCDEF";
  char out[3] = { kHex[(b >> 4) & 0x0F], kHex[b & 0x0F], '\0' };
  return std::string(out, 2);
}

inline void trimInPlace(std::string& s) {
  size_t start = 0;
  while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) start++;
  size_t end = s.size();
  while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) end--;
  if (start > 0 || end < s.size()) {
    s = s.substr(start, end - start);
  }
}

inline std::string decodeBcdPhone(const std::string& hexDigits, uint8_t toa) {
  std::string out;
  if ((toa & 0x70) == 0x10) out.push_back('+');
  for (size_t i = 0; i + 1 < hexDigits.size(); i += 2) {
    char low  = hexDigits[i + 1];
    char high = hexDigits[i];
    if (low != 'F' && low != 'f') out.push_back(low);
    if (high != 'F' && high != 'f') out.push_back(high);
  }
  return out;
}

inline void appendUtf8Codepoint(uint32_t codepoint, std::string& out) {
  if (codepoint == 0 || (codepoint >= 0xD800 && codepoint <= 0xDFFF) || codepoint > 0x10FFFF) {
    return;
  }
  if (codepoint < 0x80) {
    out.push_back(static_cast<char>(codepoint));
  } else if (codepoint < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
    out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
  } else if (codepoint < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
    out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
    out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
  }
}

// 3GPP TS 23.038 GSM 7-bit default alphabet -> Unicode code points
static constexpr uint16_t GSM7_BASIC_CP[128] = {
  0x0040, 0x00A3, 0x0024, 0x00A5, 0x00E8, 0x00E9, 0x00F9, 0x00EC,
  0x00F2, 0x00C7, 0x000A, 0x00D8, 0x00F8, 0x000D, 0x00C5, 0x00E5,
  0x0394, 0x005F, 0x03A6, 0x0393, 0x039B, 0x03A9, 0x03A0, 0x03A8,
  0x03A3, 0x0398, 0x039E, 0x001B, 0x00C6, 0x00E6, 0x00DF, 0x00C9,
  0x0020, 0x0021, 0x0022, 0x0023, 0x00A4, 0x0025, 0x0026, 0x0027,
  0x0028, 0x0029, 0x002A, 0x002B, 0x002C, 0x002D, 0x002E, 0x002F,
  0x0030, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035, 0x0036, 0x0037,
  0x0038, 0x0039, 0x003A, 0x003B, 0x003C, 0x003D, 0x003E, 0x003F,
  0x00A1, 0x0041, 0x0042, 0x0043, 0x0044, 0x0045, 0x0046, 0x0047,
  0x0048, 0x0049, 0x004A, 0x004B, 0x004C, 0x004D, 0x004E, 0x004F,
  0x0050, 0x0051, 0x0052, 0x0053, 0x0054, 0x0055, 0x0056, 0x0057,
  0x0058, 0x0059, 0x005A, 0x00C4, 0x00D6, 0x00D1, 0x00DC, 0x00A7,
  0x00BF, 0x0061, 0x0062, 0x0063, 0x0064, 0x0065, 0x0066, 0x0067,
  0x0068, 0x0069, 0x006A, 0x006B, 0x006C, 0x006D, 0x006E, 0x006F,
  0x0070, 0x0071, 0x0072, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077,
  0x0078, 0x0079, 0x007A, 0x00E4, 0x00F6, 0x00F1, 0x00FC, 0x00E0
};

inline uint16_t mapGsm7ExtensionCp(uint8_t ext) {
  switch (ext) {
    case 0x0A: return 0x000C; // Form feed
    case 0x14: return 0x005E; // ^
    case 0x28: return 0x007B; // {
    case 0x29: return 0x007D; // }
    case 0x2F: return 0x005C; // '\'
    case 0x3C: return 0x005B; // [
    case 0x3D: return 0x007E; // ~
    case 0x3E: return 0x005D; // ]
    case 0x40: return 0x007C; // |
    case 0x65: return 0x20AC; // €
    default:   return (ext < 128) ? GSM7_BASIC_CP[ext] : 0x0020;
  }
}

inline void decodeGsm7Packed(const std::string& pdu, size_t hexStart, int totalSeptets,
                             int skipSeptets, bool trimTrailingZeroPad, std::string& out) {
  if (hexStart > pdu.size() || totalSeptets <= 0) return;
  int maxBytes = static_cast<int>((pdu.size() - hexStart) / 2);
  int byteCount = std::min(maxBytes, (totalSeptets * 7 + 7) / 8);
  bool escaped = false;
  for (int s = std::max(0, skipSeptets); s < totalSeptets; s++) {
    int bitIndex = s * 7;
    int byteIndex = bitIndex / 8;
    int shift = bitIndex % 8;
    if (byteIndex >= byteCount) break;
    uint8_t b0 = hexByte(pdu, hexStart + static_cast<size_t>(byteIndex) * 2);
    uint8_t b1 = (byteIndex + 1 < byteCount)
                     ? hexByte(pdu, hexStart + static_cast<size_t>(byteIndex + 1) * 2)
                     : 0;
    uint8_t septet = static_cast<uint8_t>(((b0 >> shift) | (b1 << (8 - shift))) & 0x7F);
    if (trimTrailingZeroPad && s == totalSeptets - 1 && septet == 0x00 && !escaped) {
      break;
    }
    if (escaped) {
      appendUtf8Codepoint(mapGsm7ExtensionCp(septet), out);
      escaped = false;
    } else if (septet == 0x1B) {
      escaped = true;
    } else {
      appendUtf8Codepoint(GSM7_BASIC_CP[septet], out);
    }
  }
}

inline uint32_t fnv1a32(const char* data, size_t len) {
  uint32_t h = 2166136261UL;
  if (!data) return h;
  for (size_t i = 0; i < len; i++) {
    h ^= static_cast<uint8_t>(data[i]);
    h *= 16777619UL;
  }
  return h;
}

// R11 & S7: Mask only phone-like strings (+, digits, spaces, hyphens with >4 digits) so
// sender names in any script (ASCII, Greek, CJK, symbols) remain intact and valid UTF-8.
inline std::string maskPhoneForLog(const std::string& s) {
  size_t digits = 0;
  for (size_t i = 0; i < s.size(); i++) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c >= '0' && c <= '9') {
      digits++;
    } else if (!(c == '+' && i == 0) && c != ' ' && c != '-') {
      return s;
    }
  }
  if (digits <= 4) return s;
  return std::string((!s.empty() && s[0] == '+') ? "+" : "") + "***" + s.substr(s.size() - 4);
}

// R11: Strict UTF-8 decoder validating continuation bytes (0x80..0xBF), overlongs, and surrogates.
// Returns true on a valid code point; on invalid sequence sets outCp = '?' and advances i by 1.
inline bool nextUtf8Codepoint(const std::string& utf8, size_t& i, uint32_t& outCp) {
  const size_t len = utf8.size();
  if (i >= len) {
    outCp = 0;
    return false;
  }
  const uint8_t c = static_cast<uint8_t>(utf8[i]);
  if (c < 0x80) {
    outCp = c;
    i += 1;
    return true;
  }
  if ((c & 0xE0) == 0xC0 && i + 1 < len) {
    const uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
    if ((c1 & 0xC0) == 0x80) {
      const uint32_t cp = (static_cast<uint32_t>(c & 0x1F) << 6) | (c1 & 0x3F);
      if (cp >= 0x80) {
        outCp = cp;
        i += 2;
        return true;
      }
    }
  } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
    const uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
    const uint8_t c2 = static_cast<uint8_t>(utf8[i + 2]);
    if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
      const uint32_t cp = (static_cast<uint32_t>(c & 0x0F) << 12) |
                          (static_cast<uint32_t>(c1 & 0x3F) << 6) |
                          (c2 & 0x3F);
      if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) {
        outCp = cp;
        i += 3;
        return true;
      }
    }
  } else if ((c & 0xF8) == 0xF0 && i + 3 < len) {
    const uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
    const uint8_t c2 = static_cast<uint8_t>(utf8[i + 2]);
    const uint8_t c3 = static_cast<uint8_t>(utf8[i + 3]);
    if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) {
      const uint32_t cp = (static_cast<uint32_t>(c & 0x07) << 18) |
                          (static_cast<uint32_t>(c1 & 0x3F) << 12) |
                          (static_cast<uint32_t>(c2 & 0x3F) << 6) |
                          (c3 & 0x3F);
      if (cp >= 0x10000 && cp <= 0x10FFFF) {
        outCp = cp;
        i += 4;
        return true;
      }
    }
  }
  outCp = '?';
  i += 1;
  return false;
}

inline int utf8ToUcs2BeHex(const std::string& utf8, std::string& outHex) {
  size_t i = 0;
  const size_t len = utf8.size();
  int units = 0;
  while (i < len) {
    uint32_t cp = 0;
    nextUtf8Codepoint(utf8, i, cp);
    if (cp >= 0x10000 && cp <= 0x10FFFF) {
      cp -= 0x10000;
      uint16_t high = static_cast<uint16_t>(0xD800 | ((cp >> 10) & 0x3FF));
      uint16_t low  = static_cast<uint16_t>(0xDC00 | (cp & 0x3FF));
      outHex += byteToHex(static_cast<uint8_t>(high >> 8));
      outHex += byteToHex(static_cast<uint8_t>(high & 0xFF));
      outHex += byteToHex(static_cast<uint8_t>(low >> 8));
      outHex += byteToHex(static_cast<uint8_t>(low & 0xFF));
      units += 2;
      continue;
    }
    outHex += byteToHex(static_cast<uint8_t>((cp >> 8) & 0xFF));
    outHex += byteToHex(static_cast<uint8_t>(cp & 0xFF));
    units += 1;
  }
  return units;
}

// R11: 3GPP TS 23.040 TP-DA allows at most 20 semi-octets (digits).
inline std::string encodeRecipientBcd(const std::string& recipient, uint8_t& outDigits, uint8_t& outToa) {
  std::string clean;
  bool plus = false;
  for (size_t i = 0; i < recipient.size(); i++) {
    char c = recipient[i];
    if (c == '+' && i == 0) plus = true;
    else if (c >= '0' && c <= '9') clean.push_back(c);
  }
  outToa = plus ? 0x91 : 0x81;
  if (clean.empty() || clean.size() > 20) {
    outDigits = 0;
    return "";
  }
  outDigits = static_cast<uint8_t>(clean.size());
  if (clean.size() % 2 == 1) clean.push_back('F');
  std::string swapped;
  swapped.reserve(clean.size());
  for (size_t i = 0; i + 1 < clean.size(); i += 2) {
    swapped.push_back(clean[i + 1]);
    swapped.push_back(clean[i]);
  }
  return swapped;
}

// 3GPP TS 23.038 DCS alphabet mapping (handles message-waiting 0xC0-0xEF & reserved 0x80-0xBF)
inline SmsAlphabet alphabetFromDcs(uint8_t dcs, bool* outCompressed = nullptr) {
  if (outCompressed) *outCompressed = false;
  switch (dcs >> 4) {
    case 0x0: case 0x1: case 0x2: case 0x3:
    case 0x4: case 0x5: case 0x6: case 0x7:
      if (outCompressed && (dcs & 0x20)) *outCompressed = true;
      switch ((dcs >> 2) & 0x03) {
        case 1:  return ALPHA_8BIT;
        case 2:  return ALPHA_UCS2;
        default: return ALPHA_GSM7;
      }
    case 0xC: case 0xD: return ALPHA_GSM7;
    case 0xE:           return ALPHA_UCS2;
    case 0xF:           return (dcs & 0x04) ? ALPHA_8BIT : ALPHA_GSM7;
    default:            return ALPHA_GSM7;
  }
}

// Decode 7-octet swapped-nibble BCD TP-SCTS into ISO-8601 ("20YY-MM-DDThh:mm:ss±HH:MM")
inline std::string decodeScts(const std::string& pdu, size_t idx) {
  if (idx + 14 > pdu.size()) return "";
  auto sw = [&](size_t i) -> int {
    uint8_t b = hexByte(pdu, idx + i * 2);
    int lo = b & 0x0F;
    int hi = b >> 4;
    if (lo > 9 || hi > 9) return -1;
    return lo * 10 + hi;
  };
  int yy = sw(0), mo = sw(1), dd = sw(2), hh = sw(3), mi = sw(4), ss = sw(5);
  if (yy < 0 || mo < 1 || mo > 12 || dd < 1 || dd > 31 ||
      hh < 0 || hh > 23 || mi < 0 || mi > 59 || ss < 0 || ss > 59) {
    return "";
  }
  uint8_t tz = hexByte(pdu, idx + 12);
  int tzLo = tz & 0x07;
  int tzHi = tz >> 4;
  int quarters = (tzLo <= 9 && tzHi <= 9) ? (tzLo * 10 + tzHi) : 0;
  int offMin = quarters * 15 * ((tz & 0x08) ? -1 : 1);
  char buf[32];
  std::snprintf(buf, sizeof(buf), "20%02d-%02d-%02dT%02d:%02d:%02d%c%02d:%02d",
                yy, mo, dd, hh, mi, ss,
                offMin < 0 ? '-' : '+', std::abs(offMin) / 60, std::abs(offMin) % 60);
  return std::string(buf);
}

inline bool decodeDeliverPdu(const std::string& pdu, DecodedPdu& out) {
  out = DecodedPdu{};
  if (pdu.size() < 20) return false;
  size_t idx = 0;
  uint8_t smscLen = hexByte(pdu, idx);
  if (smscLen >= 2 && idx + 2 + static_cast<size_t>(smscLen) * 2 <= pdu.size()) {
    uint8_t smscToa = hexByte(pdu, idx + 2);
    out.smsc = decodeBcdPhone(pdu.substr(idx + 4, static_cast<size_t>(smscLen - 1) * 2), smscToa);
  }
  idx += 2 + static_cast<size_t>(smscLen) * 2;
  if (idx + 6 > pdu.size()) return false;

  uint8_t firstOctet = hexByte(pdu, idx);
  idx += 2;
  bool hasUdhi = (firstOctet & 0x40) != 0;

  uint8_t oaDigits = hexByte(pdu, idx);
  idx += 2;
  uint8_t oaToa = hexByte(pdu, idx);
  idx += 2;
  size_t oaHexLen = static_cast<size_t>((oaDigits + 1) & ~1);
  if (idx + oaHexLen > pdu.size()) return false;

  if ((oaToa & 0x70) == 0x50) {
    int septets = (static_cast<int>(oaDigits) * 4) / 7;
    bool trimPad = (((static_cast<int>(oaDigits) * 4) % 7) == 0 && ((oaHexLen / 2) % 7 == 0));
    decodeGsm7Packed(pdu, idx, septets, 0, trimPad, out.sender);
    trimInPlace(out.sender);
  } else {
    out.sender = decodeBcdPhone(pdu.substr(idx, oaHexLen), oaToa);
  }
  idx += oaHexLen;

  if (idx + 20 > pdu.size()) return false;
  idx += 2; // PID
  uint8_t dcs = hexByte(pdu, idx);
  out.dcs = dcs;
  idx += 2;
  out.sentAt = decodeScts(pdu, idx);
  idx += 14; // SCTS (7 bytes)
  if (idx + 2 > pdu.size()) return false;

  uint8_t udl = hexByte(pdu, idx);
  idx += 2;

  size_t udStart = idx;
  size_t udSkipBytes = 0;
  if (hasUdhi && udStart + 2 <= pdu.size()) {
    uint8_t udhl = hexByte(pdu, udStart);
    size_t skipCandidate = 1 + static_cast<size_t>(udhl);
    if (udStart + skipCandidate * 2 <= pdu.size()) {
      udSkipBytes = skipCandidate;
      out.udh = pdu.substr(udStart, udSkipBytes * 2);
      for (char& ch : out.udh) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      }
    }
  }

  SmsAlphabet alpha = alphabetFromDcs(dcs, &out.compressedDcs);
  if (alpha == ALPHA_UCS2) {
    size_t pos = udStart + udSkipBytes * 2;
    size_t endPos = std::min(pdu.size(), udStart + static_cast<size_t>(udl) * 2);
    while (pos + 3 < endPos) {
      uint16_t cp = static_cast<uint16_t>((static_cast<uint16_t>(hexByte(pdu, pos)) << 8) | hexByte(pdu, pos + 2));
      pos += 4;
      if (cp >= 0xD800 && cp <= 0xDBFF && pos + 3 < endPos) {
        uint16_t low = static_cast<uint16_t>((static_cast<uint16_t>(hexByte(pdu, pos)) << 8) | hexByte(pdu, pos + 2));
        if (low >= 0xDC00 && low <= 0xDFFF) {
          pos += 4;
          uint32_t fullCp = 0x10000UL + ((static_cast<uint32_t>(cp - 0xD800) << 10) | (low - 0xDC00));
          appendUtf8Codepoint(fullCp, out.text);
          continue;
        }
      }
      appendUtf8Codepoint(static_cast<uint32_t>(cp), out.text);
    }
  } else if (alpha == ALPHA_8BIT) {
    size_t pos = udStart + udSkipBytes * 2;
    size_t endPos = std::min(pdu.size(), udStart + static_cast<size_t>(udl) * 2);
    while (pos + 1 < endPos) {
      uint8_t b = hexByte(pdu, pos);
      pos += 2;
      if (b >= 0x20 || b == '\n' || b == '\r' || b == '\t') {
        appendUtf8Codepoint(static_cast<uint32_t>(b), out.text);
      }
    }
  } else {
    int skipSeptets = (udSkipBytes > 0) ? static_cast<int>((udSkipBytes * 8 + 6) / 7) : 0;
    decodeGsm7Packed(pdu, udStart, static_cast<int>(udl), skipSeptets, false, out.text);
  }
  return true;
}

inline bool isValidSimPin(const std::string& pin) {
  if (pin.size() < 4 || pin.size() > 8) return false;
  for (char c : pin) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

inline bool isValidUssdCode(const std::string& code) {
  if (code.empty() || code.size() > 32) return false;
  for (char c : code) {
    if (!std::isdigit(static_cast<unsigned char>(c)) && c != '*' && c != '#') return false;
  }
  return true;
}

inline bool isPureUcs2Hex(const std::string& s) {
  if (s.size() < 4 || (s.size() % 4) != 0) return false;
  for (char c : s) {
    if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

inline std::string decodeUcs2BeHex(const std::string& hexStr) {
  std::string out;
  out.reserve(hexStr.size() / 2);
  size_t pos = 0;
  const size_t n = hexStr.size();
  while (pos + 3 < n) {
    uint16_t cp = static_cast<uint16_t>((static_cast<uint16_t>(hexByte(hexStr, pos)) << 8) | hexByte(hexStr, pos + 2));
    pos += 4;
    if (cp >= 0xD800 && cp <= 0xDBFF && pos + 3 < n) {
      uint16_t low = static_cast<uint16_t>((static_cast<uint16_t>(hexByte(hexStr, pos)) << 8) | hexByte(hexStr, pos + 2));
      if (low >= 0xDC00 && low <= 0xDFFF) {
        pos += 4;
        uint32_t fullCp = 0x10000UL + ((static_cast<uint32_t>(cp - 0xD800) << 10) | (low - 0xDC00));
        appendUtf8Codepoint(fullCp, out);
        continue;
      }
    }
    if (cp != 0) appendUtf8Codepoint(static_cast<uint32_t>(cp), out);
  }
  return out;
}

// N6: Cell Broadcast / USSD DCS (3GPP TS 23.038 section 5):
// Only decode USSD body as UCS-2 when DCS explicitly specifies UCS-2 (0x11 language-prefixed
// or 0x40..0x7F general coding group with alphabet bits 3..2 == 10, e.g. 0x48 = 72).
inline bool isUssdDcsUcs2(int dcs) {
  if (dcs < 0 || dcs > 255) return false;
  return (dcs == 0x11) || (((dcs & 0xC0) == 0x40) && ((dcs & 0x0C) == 0x08));
}

inline std::string decodeUssdReply(const std::string& body, int dcs) {
  if (!isUssdDcsUcs2(dcs) || !isPureUcs2Hex(body)) {
    return body;
  }
  if (dcs == 0x11 && body.size() >= 8) {
    // R6 & S3: Strip a DCS 0x11 language prefix ONLY when bytes actually encode two lowercase
    // ISO 639-1 letters:
    //   - 3GPP TS 23.038 §5: 2 GSM-7 lowercase letters packed into 2 octets (top 2 padding bits = 0)
    //   - Non-standard layout: 2 lowercase letters as UCS-2 ("00xx00yy")
    auto isLower = [](uint8_t c) { return c >= 'a' && c <= 'z'; };
    const uint8_t b0 = hexByte(body, 0);
    const uint8_t b1 = hexByte(body, 2);
    const bool packedLang = isLower(static_cast<uint8_t>(b0 & 0x7F)) &&
                            ((b1 & 0xC0) == 0) &&
                            isLower(static_cast<uint8_t>(((b1 << 1) | (b0 >> 7)) & 0x7F));
    const bool ucs2Lang = (b0 == 0x00) && isLower(b1) &&
                          (hexByte(body, 4) == 0x00) && isLower(hexByte(body, 6));
    if (packedLang || ucs2Lang) {
      std::string text = decodeUcs2BeHex(body.substr(ucs2Lang ? 8 : 4));
      trimInPlace(text);
      if (!text.empty()) return text;
    }
  }
  std::string decoded = decodeUcs2BeHex(body);
  if (decoded.empty()) return body;
  return decoded;
}

// M10 / L10: Shared configuration validators (used by both /api/config and WS set_config)
inline bool isValidNodeId(const std::string& s) {
  // "T-Call-Relay-" (13) + 19 == 32 bytes (IEEE 802.11 max SSID length)
  if (s.empty() || s.size() > 19) return false;
  for (char c : s) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (!std::isalnum(uc) && c != '-' && c != '_') return false;
  }
  return true;
}

inline bool hasControlOrSpace(const std::string& s) {
  for (char c : s) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (uc <= 0x20 || uc >= 0x7F) return true;
  }
  return false;
}

inline bool isValidWsUrl(const std::string& s) {
  if (s.empty()) return true;
  if (s.size() > 200 || hasControlOrSpace(s)) return false;
  bool okScheme = (s.rfind("wss://", 0) == 0 && s.size() > 6) ||
                  (s.rfind("ws://", 0) == 0 && s.size() > 5);
  return okScheme;
}

inline bool isValidHttpBase(const std::string& s) {
  if (s.empty()) return true;
  if (s.size() > 200 || hasControlOrSpace(s)) return false;
  bool okScheme = (s.rfind("https://", 0) == 0 && s.size() > 8) ||
                  (s.rfind("http://", 0) == 0 && s.size() > 7);
  return okScheme;
}

inline bool isValidIpv4(const std::string& s) {
  if (s.empty()) return true;
  if (s.size() < 7 || s.size() > 15) return false;
  int parts = 0;
  size_t i = 0;
  while (i < s.size()) {
    if (parts >= 4) return false;
    if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
    int val = 0;
    int digits = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
      val = val * 10 + (s[i] - '0');
      digits++;
      if (digits > 3 || val > 255) return false;
      i++;
    }
    parts++;
    if (i < s.size()) {
      if (s[i] != '.') return false;
      i++;
      if (i == s.size()) return false;
    }
  }
  return parts == 4;
}

inline bool isValidNtpHost(const std::string& s) {
  if (s.empty() || s.size() > 128 || hasControlOrSpace(s)) return false;
  return true;
}

inline bool isValidNtpTz(const std::string& s) {
  if (s.empty() || s.size() > 64) return false;
  for (char c : s) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 0x20 || uc >= 0x7F) return false;
  }
  return true;
}

// R8 & S5: min_spiffs NVS partition is 20 KB (5 pages, 1 reserved for GC, shared with Wi-Fi/PHY & keys).
// One custom CA up to 8192 B fits cleanly; replacing an existing CA > ~4 KB requires clearing it first
// because NVS writes the new blob before erasing the old one.
static constexpr size_t MAX_CUSTOM_CA_PEM_BYTES = 8192;

inline bool isValidCustomCaPem(const std::string& s) {
  if (s.empty()) return true;
  if (s.size() > MAX_CUSTOM_CA_PEM_BYTES) return false;
  return (s.find("-----BEGIN CERTIFICATE-----") != std::string::npos) &&
         (s.find("-----END CERTIFICATE-----") != std::string::npos);
}

// I1 & M8: Outbound SMS encoding — GSM-7 (160/153 septets, DCS 00) with automatic safe UCS-2
// fallback (70/67 code units, DCS 08), never splitting GSM-7 0x1B escapes or UTF-16 surrogate pairs,
// and enforcing a maximum part cap (default 10 parts).
struct SubmitPduBatch {
  bool                     useGsm7 = false;
  std::vector<std::string> fullPdus;
  std::vector<int>         tpduByteLens;
  std::string              error;
};

inline bool mapCpToGsm7Extension(uint32_t cp, uint8_t& outExt) {
  switch (cp) {
    case 0x000C: outExt = 0x0A; return true; // Form feed
    case 0x005E: outExt = 0x14; return true; // ^
    case 0x007B: outExt = 0x28; return true; // {
    case 0x007D: outExt = 0x29; return true; // }
    case 0x005C: outExt = 0x2F; return true; // '\'
    case 0x005B: outExt = 0x3C; return true; // [
    case 0x007E: outExt = 0x3D; return true; // ~
    case 0x005D: outExt = 0x3E; return true; // ]
    case 0x007C: outExt = 0x40; return true; // |
    case 0x20AC: outExt = 0x65; return true; // €
    default: return false;
  }
}

inline bool utf8ToGsm7Septets(const std::string& utf8, std::vector<uint8_t>& outSeptets) {
  outSeptets.clear();
  outSeptets.reserve(utf8.size());
  size_t i = 0;
  const size_t len = utf8.size();
  while (i < len) {
    uint32_t cp = 0;
    if (!nextUtf8Codepoint(utf8, i, cp)) {
      return false; // Invalid UTF-8 byte sequence -> fall back to UCS-2 replacement
    }
    if (cp >= 0x10000) {
      return false; // 4-byte UTF-8 (emoji) -> UCS-2
    }
    int basicIdx = -1;
    for (int k = 0; k < 128; k++) {
      if (k == 0x1B) continue; // escape slot
      if (GSM7_BASIC_CP[k] == cp) {
        basicIdx = k;
        break;
      }
    }
    if (basicIdx >= 0) {
      outSeptets.push_back(static_cast<uint8_t>(basicIdx));
      continue;
    }
    uint8_t ext = 0;
    if (mapCpToGsm7Extension(cp, ext)) {
      outSeptets.push_back(0x1B);
      outSeptets.push_back(ext);
      continue;
    }
    return false;
  }
  return true;
}

inline void packGsm7Septets(const uint8_t* septets, size_t count, uint8_t fillBits, std::string& outHex) {
  uint32_t acc = 0;
  int bits = static_cast<int>(fillBits);
  for (size_t i = 0; i < count; i++) {
    acc |= (static_cast<uint32_t>(septets[i] & 0x7F) << bits);
    bits += 7;
    while (bits >= 8) {
      outHex += byteToHex(static_cast<uint8_t>(acc & 0xFF));
      acc >>= 8;
      bits -= 8;
    }
  }
  if (bits > 0) {
    // Per 3GPP TS 23.038 6.1.2.1.1: pad 7 trailing spare bits (bits == 1) with <CR> (0x0D)
    // so an ambiguous trailing 0x00 cannot render as '@'.
    if (bits == 1) {
      acc |= (static_cast<uint32_t>(0x0D) << 1);
    }
    outHex += byteToHex(static_cast<uint8_t>(acc & 0xFF));
  }
}

inline void utf8ToUcs2Units(const std::string& utf8, std::vector<uint16_t>& outUnits) {
  outUnits.clear();
  outUnits.reserve(utf8.size());
  size_t i = 0;
  const size_t len = utf8.size();
  while (i < len) {
    uint32_t cp = 0;
    nextUtf8Codepoint(utf8, i, cp);
    if (cp >= 0x10000 && cp <= 0x10FFFF) {
      cp -= 0x10000;
      outUnits.push_back(static_cast<uint16_t>(0xD800 | ((cp >> 10) & 0x3FF)));
      outUnits.push_back(static_cast<uint16_t>(0xDC00 | (cp & 0x3FF)));
      continue;
    }
    outUnits.push_back(static_cast<uint16_t>(cp & 0xFFFF));
  }
}

inline bool buildSubmitPdus(const std::string& recipient, const std::string& text,
                            uint8_t refNum, SubmitPduBatch& out, size_t maxParts = 10) {
  out = SubmitPduBatch{};
  uint8_t addrDigits = 0, addrToa = 0x91;
  std::string addrBcd = encodeRecipientBcd(recipient, addrDigits, addrToa);
  if (addrDigits == 0) {
    out.error = "Invalid recipient number";
    return false;
  }

  std::vector<uint8_t> septets;
  if (utf8ToGsm7Septets(text, septets)) {
    out.useGsm7 = true;
    std::vector<std::pair<size_t, size_t>> spans;
    if (septets.size() <= 160) {
      spans.push_back({0, septets.size()});
    } else {
      size_t pos = 0;
      while (pos < septets.size()) {
        size_t chunk = std::min<size_t>(153, septets.size() - pos);
        // Never split a 2-septet GSM-7 extension sequence (0x1B + ext) across parts
        if (chunk > 1 && pos + chunk < septets.size() && septets[pos + chunk - 1] == 0x1B) {
          chunk--;
        }
        spans.push_back({pos, chunk});
        pos += chunk;
        if (spans.size() > maxParts) {
          out.error = "SMS too long: exceeds maximum " + std::to_string(maxParts) + " GSM-7 parts";
          return false;
        }
      }
    }
    const size_t totalParts = spans.size();
    for (size_t idx = 0; idx < totalParts; idx++) {
      const size_t start = spans[idx].first;
      const size_t count = spans[idx].second;
      std::string tpdu;
      tpdu += (totalParts > 1) ? "51" : "11"; // SMS-SUBMIT + relative VP [+ UDHI]
      tpdu += "00";                           // TP-MR
      tpdu += byteToHex(addrDigits);
      tpdu += byteToHex(addrToa);
      tpdu += addrBcd;
      tpdu += "00";                           // TP-PID
      tpdu += "00";                           // TP-DCS = GSM 7-bit default alphabet
      tpdu += "AA";                           // TP-VP = 4 days
      if (totalParts > 1) {
        // 6-byte UDH = 48 bits -> 7 septets (1 fill bit)
        uint8_t udl = static_cast<uint8_t>(7 + count);
        tpdu += byteToHex(udl);
        tpdu += "050003";
        tpdu += byteToHex(refNum);
        tpdu += byteToHex(static_cast<uint8_t>(totalParts));
        tpdu += byteToHex(static_cast<uint8_t>(idx + 1));
        packGsm7Septets(septets.data() + start, count, 1, tpdu);
      } else {
        uint8_t udl = static_cast<uint8_t>(count);
        tpdu += byteToHex(udl);
        if (count > 0) {
          packGsm7Septets(septets.data(), count, 0, tpdu);
        }
      }
      out.tpduByteLens.push_back(static_cast<int>(tpdu.size() / 2));
      out.fullPdus.push_back("00" + tpdu);
    }
    return true;
  }

  // UCS-2 fallback (M8: never split a UTF-16 high/low surrogate pair across part boundaries)
  out.useGsm7 = false;
  std::vector<uint16_t> units;
  utf8ToUcs2Units(text, units);
  std::vector<std::pair<size_t, size_t>> spans;
  if (units.size() <= 70) {
    spans.push_back({0, units.size()});
  } else {
    size_t pos = 0;
    while (pos < units.size()) {
      size_t chunk = std::min<size_t>(67, units.size() - pos);
      if (chunk > 1 && pos + chunk < units.size()) {
        uint16_t last = units[pos + chunk - 1];
        if (last >= 0xD800 && last <= 0xDBFF) {
          chunk--;
        }
      }
      spans.push_back({pos, chunk});
      pos += chunk;
      if (spans.size() > maxParts) {
        out.error = "SMS too long: exceeds maximum " + std::to_string(maxParts) + " UCS-2 parts";
        return false;
      }
    }
  }
  const size_t totalParts = spans.size();
  for (size_t idx = 0; idx < totalParts; idx++) {
    const size_t start = spans[idx].first;
    const size_t count = spans[idx].second;
    std::string tpdu;
    tpdu += (totalParts > 1) ? "51" : "11";
    tpdu += "00";
    tpdu += byteToHex(addrDigits);
    tpdu += byteToHex(addrToa);
    tpdu += addrBcd;
    tpdu += "00";
    tpdu += "08"; // TP-DCS = UCS-2 (16-bit)
    tpdu += "AA";
    if (totalParts > 1) {
      uint8_t udl = static_cast<uint8_t>(6 + count * 2);
      tpdu += byteToHex(udl);
      tpdu += "050003";
      tpdu += byteToHex(refNum);
      tpdu += byteToHex(static_cast<uint8_t>(totalParts));
      tpdu += byteToHex(static_cast<uint8_t>(idx + 1));
    } else {
      uint8_t udl = static_cast<uint8_t>(count * 2);
      tpdu += byteToHex(udl);
    }
    for (size_t j = 0; j < count; j++) {
      uint16_t u = units[start + j];
      tpdu += byteToHex(static_cast<uint8_t>((u >> 8) & 0xFF));
      tpdu += byteToHex(static_cast<uint8_t>(u & 0xFF));
    }
    out.tpduByteLens.push_back(static_cast<int>(tpdu.size() / 2));
    out.fullPdus.push_back("00" + tpdu);
  }
  return true;
}

// U5: Worst-case NVS entries needed for one string key (1 entry header + ceil((len+1)/32) data entries).
inline size_t estimateNvsStringEntries(size_t strLen) {
  return 1U + ((strLen + 1U + 31U) / 32U);
}

// U6: Fixed-offset firmware version descriptor in .rodata_custom_desc (image offset 0x120 right after esp_app_desc_t).
// Cryptographically authenticated once Update.end() verifies the ECDSA-P256 image signature.
static constexpr size_t   kOtaCustomDescOffset = 0x120U;
static constexpr uint32_t kOtaCustomDescMagic  = 0x31564354UL; // "TCV1" little-endian

struct __attribute__((packed)) OtaVersionDesc {
  uint32_t magic;
  uint32_t fw_seq;
  uint32_t min_seq;
  char     version[20];
};
static_assert(sizeof(OtaVersionDesc) == 32, "OtaVersionDesc must be 32 bytes");
static constexpr size_t kOtaHeaderCheckBytes = kOtaCustomDescOffset + sizeof(OtaVersionDesc);

// Validate the first kOtaHeaderCheckBytes of a streamed ESP32 firmware image against downgrades.
inline bool checkOtaHeaderAntiDowngrade(const uint8_t* hdr, size_t hdrLen,
                                        uint32_t currentSeq, bool requireDesc,
                                        bool allowDowngrade,
                                        uint32_t* outIncomingSeq,
                                        std::string& outErr) {
  if (!hdr || hdrLen < kOtaHeaderCheckBytes) {
    outErr = "OTA rejected: firmware image truncated before version descriptor";
    return false;
  }
  if (hdr[0] != 0xE9) {
    outErr = "Verify Bin Header Failed (not an ESP32 firmware image)";
    return false;
  }
  uint32_t magic = 0;
  uint32_t incomingSeq = 0;
  std::memcpy(&magic, hdr + kOtaCustomDescOffset, sizeof(magic));
  std::memcpy(&incomingSeq, hdr + kOtaCustomDescOffset + 4U, sizeof(incomingSeq));
  if (magic != kOtaCustomDescMagic) {
    if (requireDesc && !allowDowngrade) {
      outErr = "OTA rejected: image missing anti-downgrade descriptor (pre-2.9.4 image)";
      return false;
    }
    if (outIncomingSeq) *outIncomingSeq = 0;
    return true;
  }
  if (outIncomingSeq) *outIncomingSeq = incomingSeq;
  if (!allowDowngrade && incomingSeq < currentSeq) {
    outErr = "OTA downgrade rejected (image seq " + std::to_string(incomingSeq) +
             " < running seq " + std::to_string(currentSeq) + ")";
    return false;
  }
  return true;
}

// v2.9.8: Valid IP5306 power/battery operating modes stored in NVS ("pmu_mode").
inline bool isValidPmuMode(const std::string& mode) {
  return mode == "auto" ||
         mode == "no_battery" ||
         mode == "ups_100" ||
         mode == "ups_80" ||
         mode == "ups_80_cold_reset";
}

// v2.9.9 (Y2): Distinguish an empty JST battery connector floating on the IP5306 charger output
// from a real (including deeply discharged) LiPo cell. Only a high charger-on reading (>=4100 mV)
// that collapses by >=600 mV within 350 ms of disabling the charger AND drops READ4 to 0xF0
// indicates no battery; a deeply discharged real LiPo does not float at >=4100 mV and stays on charge.
inline bool isIp5306FloatingNoBattery(int adcOnMv, int adcOffMv, uint8_t r78Off) {
  return (adcOnMv >= 4100) &&
         ((adcOnMv - adcOffMv) >= 600) &&
         ((r78Off & 0xF0U) == 0xF0U);
}

// v2.9.8 / v2.9.9 (Y4): Hysteresis + minimum dwell decision for IP5306 80% charge cap (SYS_CTL0 bit 4).
// Stops charging at >=4020 mV (~80% SoC, resting OCV) and resumes at <=3920 mV (~70% SoC);
// enforces minDwellMs between state changes to prevent rapid toggling on high-R_int cells
// (except immediate safety cutoff at >=4120 mV resting OCV).
inline bool ip5306NextChargerState(bool currentlyCharging, int batteryMv, bool cap80,
                                   uint32_t elapsedSinceToggleMs = 600000UL,
                                   uint32_t minDwellMs = 600000UL) {
  if (!cap80) return true;
  if (currentlyCharging && batteryMv >= 4120) return false;
  if (elapsedSinceToggleMs < minDwellMs) return currentlyCharging;
  if (batteryMv >= 4020) return false;
  if (batteryMv <= 3920) return true;
  return currentlyCharging;
}

// v2.9.14 (AB1 & AB2): Decide action while actively charging in an 80% mode.
// With CHG_CTL0/CHG_CTL2 bits 1:0 cleared, the IP5306 still charges at ~4.20 V CV (0x20 is only
// the full-stop level, not a voltage ceiling), so never stop immediately on an under-charge reading.
// Route every reading >=4020 mV (after dwell) or >=4120 mV (during dwell) through the 30s-throttled
// 250ms resting-OCV check so cell/wiring IR drop never stops short of 80%.
enum class Ip5306Cap80ChargeAction {
  KeepCharging = 0,
  MeasureOcv   = 1
};

inline Ip5306Cap80ChargeAction ip5306Cap80ChargeAction(int underChargeMv,
                                                       uint32_t dwellElapsedMs,
                                                       uint32_t minDwellMs,
                                                       uint32_t ocvElapsedMs,
                                                       uint32_t ocvThrottleMs) {
  const bool needOcv = (dwellElapsedMs >= minDwellMs)
                         ? (underChargeMv >= 4020)
                         : (underChargeMv >= 4120);
  if (needOcv && ocvElapsedMs >= ocvThrottleMs) {
    return Ip5306Cap80ChargeAction::MeasureOcv;
  }
  return Ip5306Cap80ChargeAction::KeepCharging;
}

// v2.9.14 (AB2): If a resting-OCV pause triggered at >=4020 mV drops below 3350 mV, the rail
// likely collapsed because the battery was unplugged while charging; trigger the full no-battery probe.
inline bool isIp5306Cap80OcvDropUnplugged(int restingOcvMv) {
  return restingOcvMv < 3350;
}

// v2.9.13 (AA4): Detect IP5306 CHG_CTL0 (0x20) / CHG_CTL2 (0x22) registers whose lower 2 bits are
// already cleared to 00/00 (4.14 V full-stop / 0 mV boost from an earlier 80% mode) so we never store them as originals.
inline bool isIp5306ChgRegsAlreadyLowered(uint8_t chg0, uint8_t chg2) {
  return ((chg0 & 0x03U) == 0U) && ((chg2 & 0x03U) == 0U);
}

// v2.9.14 (AB3): Restore IP5306 power-on reset lower 2 bits per vendor register doc V1.21
// (CHG_CTL0 bits 1:0 = 10 -> 4.185 V full-stop; CHG_CTL2 bits 1:0 = 01 -> +14 mV boost)
// while preserving the chip's own upper 6 bits untouched.
inline void ip5306ApplyDefaultChgBits(uint8_t curChg0, uint8_t curChg2,
                                      uint8_t& outChg0, uint8_t& outChg2) {
  outChg0 = static_cast<uint8_t>((curChg0 & ~0x03U) | 0x02U);
  outChg2 = static_cast<uint8_t>((curChg2 & ~0x03U) | 0x01U);
}

// v2.9.13 (AA3): Wrap-safe monotonic elapsed helper that clamps to 0 when nowMs precedes startMs
// (e.g. when a long resumeModemFromCooldown() updated startMs later in the same loop() pass).
inline uint32_t elapsedMsSafe(uint32_t nowMs, uint32_t startMs) {
  if (startMs == 0U) return 0U;
  int32_t diff = static_cast<int32_t>(nowMs - startMs);
  return (diff > 0) ? static_cast<uint32_t>(diff) : 0U;
}

inline bool isOtaModemRollbackDue(uint32_t nowMs, uint32_t modemClockStartMs,
                                  bool cooldownActive, uint32_t timeoutMs = 240000UL) {
  if (cooldownActive || modemClockStartMs == 0U) return false;
  return elapsedMsSafe(nowMs, modemClockStartMs) >= timeoutMs;
}

// v2.9.12 (Z2): Parse MNC digit length (2 or 3) from SIM EF_AD (0x6FAD / 28589) AT+CRSM response.
// Example: +CRSM: 144,0,"00000002" -> low 4 bits of byte 4 = 2. Returns 0 if unknown/invalid.
inline int parseSimMncLengthFromEfAd(const std::string& crsmResp) {
  size_t pos = crsmResp.find("+CRSM:");
  if (pos == std::string::npos) return 0;
  size_t lineEnd = crsmResp.find_first_of("\r\n", pos);
  std::string line = (lineEnd == std::string::npos)
    ? crsmResp.substr(pos + 6)
    : crsmResp.substr(pos + 6, lineEnd - (pos + 6));
  // Require SW1=144, SW2=0 (success)
  size_t c1 = line.find(',');
  size_t c2 = (c1 != std::string::npos) ? line.find(',', c1 + 1) : std::string::npos;
  if (c1 == std::string::npos || c2 == std::string::npos) return 0;
  std::string sw1 = line.substr(0, c1);
  std::string sw2 = line.substr(c1 + 1, c2 - c1 - 1);
  auto trimSpaces = [](std::string& s) {
    size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) { s.clear(); return; }
    size_t b = s.find_last_not_of(" \t");
    s = s.substr(a, b - a + 1);
  };
  trimSpaces(sw1);
  trimSpaces(sw2);
  if (sw1 != "144" || sw2 != "0") return 0;
  size_t q1 = line.find('"', c2 + 1);
  size_t q2 = (q1 != std::string::npos) ? line.find('"', q1 + 1) : std::string::npos;
  if (q1 == std::string::npos || q2 == std::string::npos || (q2 - q1 - 1) < 8) return 0;
  auto hexVal = [](char ch) -> int {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    return -1;
  };
  int hi = hexVal(line[q1 + 7]); // Byte 4 high nibble (hex index 6)
  int lo = hexVal(line[q1 + 8]); // Byte 4 low nibble  (hex index 7)
  if (hi < 0 || lo < 0) return 0;
  int mncLen = lo & 0x0F;
  return (mncLen == 2 || mncLen == 3) ? mncLen : 0;
}

// v2.9.9 / v2.9.12 (Z2): Extract 5- or 6-digit Home PLMN (MCC+MNC) from a numeric 14-16 digit IMSI.
// Requires an explicit valid MNC length (2 or 3, read from SIM EF_AD); returns "" when unknown so
// 3-digit MNC SIMs are never forced onto a truncated 5-digit PLMN.
inline std::string extractHomePlmn(const std::string& imsi, int mncLen = 0) {
  if (mncLen != 2 && mncLen != 3) return "";
  if (imsi.size() < 14 || imsi.size() > 16) return "";
  for (char c : imsi) {
    if (c < '0' || c > '9') return "";
  }
  return imsi.substr(0, static_cast<size_t>(3 + mncLen));
}

// v2.9.11: Clamp requested SIM800 cooldown pause duration (0 = resume immediately; <0 = 300s default; 30..1800s).
inline uint32_t clampModemCooldownSec(int requestedSec) {
  if (requestedSec == 0) return 0U;
  if (requestedSec < 0) return 300U;
  if (requestedSec < 30) return 30U;
  if (requestedSec > 1800) return 1800U;
  return static_cast<uint32_t>(requestedSec);
}

// v2.9.12 (Z2): Parse the <mode> field from an AT+COPS? response ("+COPS: <mode>[,<format>,<oper>]").
// Returns 0..4 on valid mode, or -1 if missing/malformed.
inline int parseCopsMode(const std::string& copsResp) {
  size_t pos = copsResp.find("+COPS:");
  if (pos == std::string::npos) return -1;
  size_t lineStart = pos + 6;
  size_t lineEnd = copsResp.find_first_of("\r\n", lineStart);
  std::string line = (lineEnd == std::string::npos)
    ? copsResp.substr(lineStart)
    : copsResp.substr(lineStart, lineEnd - lineStart);
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
  if (i >= line.size() || line[i] < '0' || line[i] > '4') return -1;
  if (i + 1 < line.size() && line[i + 1] != ',' && line[i + 1] != ' ' && line[i + 1] != '\t') {
    return -1;
  }
  return line[i] - '0';
}

// v2.9.12 (Z2): Return true when AT+COPS? reports ANY non-automatic mode (1, 2, 3, or 4),
// including manual mode with an operator name ("+COPS: 1,2,\"20205\""), which persists in SIM800 NVRAM.
inline bool isCopsModeNonAuto(const std::string& copsResp) {
  int mode = parseCopsMode(copsResp);
  return (mode > 0);
}

}  // namespace pdu_core
