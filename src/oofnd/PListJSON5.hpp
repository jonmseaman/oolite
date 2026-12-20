/*	oofnd/PListJSON5.hpp
        oo::parseJSON5PList(): a JSON5 1.0.0 document (https://spec.json5.org)
   read into the same oo::PList tree the OpenStep and XML readers produce, so a
   data file can be <name>.json5 instead of <name>.plist (oofnd/PListFile.hpp).

            auto r = oo::parseJSON5PList(bytes);  // std::expected<PList, ...>

   An error's message is as below; log r.error().description() as the plist
   readers' errors are logged.

        Mapping:

          * object -> dict, array -> array, string -> string, true/false ->
   bool.
          * A number with no fraction and no exponent (decimal or 0x hex) ->
   integer: signed when it fits int64_t, unsigned when it fits uint64_t, else
   real. Anything else (".5", "5.", "1e3", Infinity, NaN) -> real. "-0" is the
   integer 0.
          * {"$data": "<base64>"} -> data and {"$date": "YYYY-MM-DDTHH:MM:SSZ"}
   -> date, for an object with exactly that one key and a string value. Bad
   base64 or a bad date is an error.
          * null is an error: a property list has no null.

        Strings are UTF-8 (anything else is an error). A \u escape for half
   of a surrogate pair needs the other half next to it: alone it is an error.
   A control character inside a string (a raw tab, say) is an error too; write
   it as an escape. Repeated keys: the last wins, as in the OpenStep
   reader. Bare keys are ASCII identifiers, \u escapes, or any non-ASCII
   character that is not whitespace or a line terminator (looser than ES5's
   IdentifierName, which needs Unicode category tables). Arrays and objects may
   nest 512 deep.

        Errors read "JSON5 parse failed at line L, column C - <reason>": lines
   end at LF, CR, CRLF, U+2028 and U+2029; columns count bytes from 1.

        The parsing is yyjson's (PListJSON5.cpp); this header has the pieces
   that are Oolite's own: the $data and $date forms and the UTF-8 helpers the
   error positions and the converter tool use.
*/

#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "oofnd/Data.hpp"
#include "oofnd/PList.hpp"

namespace oo {

namespace plist_detail {

inline constexpr unsigned kJSON5MaxDepth = 512;

// Appends one code point as UTF-8; a surrogate (U+D800-U+DFFF) gets its own
// 3-byte sequence (WTF-8).
inline void appendCodePointWTF8(std::string& out, std::uint32_t c) {
  if (c < 0x80) {
    out += static_cast<char>(c);
  } else if (c < 0x800) {
    out += static_cast<char>(0xC0 | (c >> 6));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    out += static_cast<char>(0xE0 | (c >> 12));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (c >> 18));
    out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  }
}

// Strict UTF-8: one code point at s[i]. Length 0 when the bytes there are not
// a well-formed sequence (overlong forms, encoded surrogates and values past
// U+10FFFF included).
inline std::size_t decodeUtf8At(std::string_view s, std::size_t i,
                                std::uint32_t& c) noexcept {
  const auto byte = [&](std::size_t k) -> unsigned {
    return i + k < s.size() ? static_cast<unsigned char>(s[i + k]) : 0x100;
  };
  const auto cont = [&](std::size_t k) { return (byte(k) & 0xC0) == 0x80; };
  const unsigned b = byte(0);
  if (b < 0x80) {
    c = b;
    return 1;
  }
  if (b >= 0xC2 && b <= 0xDF && cont(1)) {
    c = ((b & 0x1F) << 6) | (byte(1) & 0x3F);
    return 2;
  }
  if (b >= 0xE0 && b <= 0xEF && cont(1) && cont(2)) {
    c = ((b & 0x0F) << 12) | ((byte(1) & 0x3F) << 6) | (byte(2) & 0x3F);
    if (c < 0x800 || (c >= 0xD800 && c <= 0xDFFF)) return 0;
    return 3;
  }
  if (b >= 0xF0 && b <= 0xF4 && cont(1) && cont(2) && cont(3)) {
    c = ((b & 0x07) << 18) | ((byte(1) & 0x3F) << 12) |
        ((byte(2) & 0x3F) << 6) | (byte(3) & 0x3F);
    if (c < 0x10000 || c > 0x10FFFF) return 0;
    return 4;
  }
  return 0;
}

constexpr bool isJSON5LineTerminator(std::uint32_t c) noexcept {
  return c == 0x0A || c == 0x0D || c == 0x2028 || c == 0x2029;
}

constexpr bool isJSON5Digit(char c) noexcept { return c >= '0' && c <= '9'; }

constexpr int json5HexValue(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Standard base64 with '=' padding and nothing else (what writeJSON5PList
// writes). nullopt for anything malformed.
inline std::optional<Data> decodeStrictBase64(std::string_view s) {
  const auto value = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  if (s.size() % 4 != 0) return std::nullopt;
  std::vector<std::uint8_t> out;
  out.reserve(s.size() / 4 * 3);
  for (std::size_t i = 0; i < s.size(); i += 4) {
    const bool last = i + 4 == s.size();
    const int a = value(s[i]);
    const int b = value(s[i + 1]);
    if (a < 0 || b < 0) return std::nullopt;
    out.push_back(static_cast<std::uint8_t>((a << 2) | (b >> 4)));
    if (last && s[i + 2] == '=') {
      if (s[i + 3] != '=' || (b & 0x0F) != 0) return std::nullopt;
      break;
    }
    const int c = value(s[i + 2]);
    if (c < 0) return std::nullopt;
    out.push_back(static_cast<std::uint8_t>(((b & 0x0F) << 4) | (c >> 2)));
    if (last && s[i + 3] == '=') {
      if ((c & 0x03) != 0) return std::nullopt;
      break;
    }
    const int d = value(s[i + 3]);
    if (d < 0) return std::nullopt;
    out.push_back(static_cast<std::uint8_t>(((c & 0x03) << 6) | d));
  }
  return Data(out.data(), out.size());
}

// "YYYY-MM-DDTHH:MM:SSZ" exactly, with fields in range -> seconds since
// 2001-01-01Z (PList::Date). nullopt otherwise.
inline std::optional<double> parseJSON5Date(std::string_view s) {
  static constexpr std::string_view kShape = "dddd-dd-ddTdd:dd:ddZ";
  if (s.size() != kShape.size()) return std::nullopt;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (kShape[i] == 'd' ? !isJSON5Digit(s[i]) : s[i] != kShape[i])
      return std::nullopt;
  }
  const auto field = [&](std::size_t at, std::size_t n) {
    int v = 0;
    for (std::size_t i = at; i < at + n; ++i) v = v * 10 + (s[i] - '0');
    return v;
  };
  const int year = field(0, 4);
  const int month = field(5, 2);
  const int day = field(8, 2);
  const int hour = field(11, 2);
  const int minute = field(14, 2);
  const int second = field(17, 2);
  const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  static constexpr int kDays[] = {31, 28, 31, 30, 31, 30,
                                  31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12 || day < 1 ||
      day > kDays[month - 1] + (month == 2 && leap ? 1 : 0) || hour > 23 ||
      minute > 59 || second > 59)
    return std::nullopt;
  // days_from_civil (H. Hinnant), then from 1970-01-01 to 2001-01-01.
  const int y = year - (month <= 2 ? 1 : 0);
  const int era = (y >= 0 ? y : y - 399) / 400;
  const int yoe = y - era * 400;
  const int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const std::int64_t days =
      static_cast<std::int64_t>(era) * 146097 + doe - 719468;
  return static_cast<double>(days - 11323) * 86400.0 +
         static_cast<double>(hour * 3600 + minute * 60 + second);
}

}  // namespace plist_detail

// Defined in PListJSON5.cpp.
std::expected<PList, PListError> parseJSON5PList(std::string_view bytes);

// How writeJSONPList writes a real that is infinite or NaN, for which JSON has
// no number.
enum class JSONNonFinite {
  // The string "Infinity", "-Infinity" or "NaN": the file is strict JSON, and
  // the value reads back as a string.
  kAsString,
  // The bare word, as JSON5 has it: the value reads back as the same real, and
  // the file is JSON only to a reader that takes those words (this one does).
  kAsLiteral,
};

// A property list as JSON that parseJSON5PList reads back as the same tree:
// two-space indentation, a newline at the end, keys in the dict's order.
// Integers and reals are numbers (a real always with a fraction or an
// exponent, so it reads back as a real; a single-precision one as the
// shortest text that gives its float back), data is {"$data": "<base64>"} and a
// date {"$date": "YYYY-MM-DDTHH:MM:SSZ"}. A string holding a lone UTF-16
// surrogate is written empty, as the XML writer writes it.
//
// An error for what has no JSON form that reads back: null, a foreign object,
// and a dict whose only entry is a string under "$data" or "$date".
std::expected<Data, PListError> writeJSONPList(
    const PList& plist, JSONNonFinite nonFinite = JSONNonFinite::kAsString);

}  // namespace oo
