/*	oofnd/PListJSON5.cpp
        oo::parseJSON5PList and oo::writeJSONPList on yyjson (the bundled
   release, third_party/yyjson.wrap). yyjson.h is included here and nowhere
   else, so nothing that includes oofnd sees it.

        Reading. yyjson parses the text with its JSON5 flag, in place in a
   padded copy, and the tree it gives is converted to an oo::PList by the rules
   in PListJSON5.hpp's header comment. A number too large for 64 bits or for a
   double comes through as its source text (YYJSON_READ_BIGNUM_AS_RAW) and is
   read here as a real.

        Errors. yyjson reports a byte offset and its own wording. The messages
   this reader has always given ("JSON5 parse failed at line L, column C -
   <reason>") are rebuilt from those by a second, light pass over the source,
   which runs only after a failed read: it finds the open containers, an open
   string or comment and the bare token under the error.
*/

#include "oofnd/PListJSON5.hpp"

#include <yyjson.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "oofnd/PListWriting.hpp"

namespace oo {

namespace {

constexpr yyjson_read_flag kReadFlags =
    YYJSON_READ_JSON5 | YYJSON_READ_BIGNUM_AS_RAW | YYJSON_READ_INSITU;

struct DocFree {
  void operator()(yyjson_doc* doc) const noexcept { yyjson_doc_free(doc); }
};

PListError errorAt(std::string_view s, std::size_t at,
                   std::string_view reason) {
  std::size_t line = 1;
  std::size_t lineStart = 0;
  for (std::size_t i = 0; i < at && i < s.size();) {
    std::uint32_t c = 0;
    std::size_t n = plist_detail::decodeUtf8At(s, i, c);
    if (n == 0) n = 1;
    if (c == '\r' && i + 1 < s.size() && s[i + 1] == '\n') n = 2;
    i += n;
    if (plist_detail::isJSON5LineTerminator(c)) {
      ++line;
      lineStart = i;
    }
  }
  return PListError{"JSON5 parse failed at line " + std::to_string(line) +
                    ", column " + std::to_string(at - lineStart + 1) + " - " +
                    std::string(reason)};
}

// Runs only after a failure: a light pass over the source that finds where
// the reader was (open containers, an open string or comment, the bare token
// under the error) so the message and position can be the reader's old ones.
struct Context {
  std::vector<char> open;                   // '[' and '{'
  std::optional<std::size_t> stringStart;   // inside a string at `end`
  std::optional<std::size_t> commentStart;  // inside /* at `end`
  std::size_t tokenStart = 0;               // bare token ending at `end`
  bool inToken = false;
  std::optional<std::size_t> firstNull;
  std::optional<std::size_t> firstTooDeep;
};

bool isBare(unsigned char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
         (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || c == '+' ||
         c == '-' || c == '.' || c >= 0x80;
}

Context scan(std::string_view s, std::size_t end) {
  Context ctx;
  end = std::min(end, s.size());
  std::size_t i = 0;
  while (i < end) {
    const char c = s[i];
    ctx.inToken = false;
    if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
      while (i < end && s[i] != '\n' && s[i] != '\r' &&
             s.compare(i, 3, "\xe2\x80\xa8") != 0 &&
             s.compare(i, 3, "\xe2\x80\xa9") != 0)
        ++i;
    } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
      const std::size_t close = s.find("*/", i + 2);
      if (close == std::string_view::npos || close + 2 > end) {
        ctx.commentStart = i;
        return ctx;
      }
      i = close + 2;
    } else if (c == '"' || c == '\'') {
      const std::size_t start = i++;
      while (i < end && s[i] != c) i += s[i] == '\\' ? 2 : 1;
      if (i >= end) {
        ctx.stringStart = start;
        return ctx;
      }
      ++i;
    } else if (c == '[' || c == '{') {
      ctx.open.push_back(c);
      if (ctx.open.size() > plist_detail::kJSON5MaxDepth && !ctx.firstTooDeep)
        ctx.firstTooDeep = i;
      ++i;
    } else if (c == ']' || c == '}') {
      if (!ctx.open.empty()) ctx.open.pop_back();
      ++i;
    } else if (isBare(static_cast<unsigned char>(c))) {
      const std::size_t start = i;
      while (i < end && isBare(static_cast<unsigned char>(s[i]))) ++i;
      ctx.tokenStart = start;
      ctx.inToken = i == end;
      if (s.substr(start, i - start) == "null" && !ctx.firstNull) {
        std::size_t k = i;
        while (k < s.size() &&
               (s[k] == ' ' || s[k] == '\t' || s[k] == '\n' || s[k] == '\r'))
          ++k;
        if (k >= s.size() || s[k] != ':') ctx.firstNull = start;
      }
    } else {
      ++i;
    }
  }
  return ctx;
}

bool numberish(std::string_view s, std::size_t at) {
  if (at >= s.size()) return false;
  const char c = s[at];
  return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' ||
         c == 'I' || c == 'N';
}

// JSON5 WhiteSpace past ASCII (NBSP, BOM and the other Zs characters) and the
// two line terminators past ASCII.
constexpr bool isWideJSON5Space(std::uint32_t c) noexcept {
  return c == 0xA0 || c == 0xFEFF || c == 0x1680 ||
         (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 ||
         c == 0x202F || c == 0x205F || c == 0x3000;
}

// The offset of the wide space that ends at `at`, if one does.
std::optional<std::size_t> wideSpaceBefore(std::string_view s, std::size_t at) {
  for (std::size_t length = 2; length <= 3 && length <= at; ++length) {
    std::uint32_t c = 0;
    if (plist_detail::decodeUtf8At(s, at - length, c) == length &&
        isWideJSON5Space(c))
      return at - length;
  }
  return std::nullopt;
}

// A yyjson error as this reader's message: its position, and the reason in
// the words the reader has always used.
PListError diagnose(std::string_view s, const yyjson_read_err& err) {
  const std::string_view msg = err.msg ? err.msg : "";
  std::size_t at = err.pos;
  std::string_view reason = msg;
  const Context ctx = scan(s, at);
  const auto has = [&](std::string_view part) {
    return msg.find(part) != std::string_view::npos;
  };
  if (err.code == YYJSON_READ_ERROR_EMPTY_CONTENT || has("input length is 0")) {
    at = s.size();
    reason = "empty document";
  } else if (has("unclosed multiline comment")) {
    at = scan(s, s.size()).commentStart.value_or(at);
    reason = "unterminated comment";
  } else if (has("unexpected end of data") && scan(s, s.size()).commentStart) {
    at = *scan(s, s.size()).commentStart;
    reason = "unterminated comment";
  } else if (has("unexpected end of data")) {
    if (ctx.stringStart) {
      at = *ctx.stringStart;
      reason = "unterminated string";
    } else if (ctx.inToken && numberish(s, ctx.tokenStart)) {
      const char last = s[at - 1];
      if (at - ctx.tokenStart > 1 && (last == 'e' || last == 'E')) {
        reason = "an exponent needs digits";
      } else if (s.substr(ctx.tokenStart, at - ctx.tokenStart)
                         .find_first_of("0123456789") ==
                     std::string_view::npos ||
                 s[ctx.tokenStart] == 'I' || s[ctx.tokenStart] == 'N') {
        at = ctx.tokenStart;
        reason = "not a number";
      } else if (!ctx.open.empty()) {
        reason = ctx.open.back() == '[' ? "unterminated array"
                                        : "unterminated object";
      }
    } else if (!ctx.open.empty()) {
      reason =
          ctx.open.back() == '[' ? "unterminated array" : "unterminated object";
    } else {
      reason = "unexpected end of input";
    }
  } else if (has("expected a string key")) {
    reason = at >= s.size() ? "unterminated object" : "expected a key";
  } else if (has("expected ':' after key")) {
    reason = "expected ':' after a key";
    // yyjson takes a wide space in front of a key for a key of its own, and
    // so stops on the real one.
    if (const std::optional<std::size_t> space = wideSpaceBefore(s, at)) {
      at = *space;
      reason =
          "only plain spaces, tabs and line breaks may stand in front of a key";
    }
  } else if (has("unexpected character in key")) {
    reason = at < s.size() && s[at] == '\\'
                 ? "only \\u escapes are allowed in a key"
                 : "expected a key";
  } else if (has("unexpected control character in string")) {
    // yyjson may report the string's start; the message is about the
    // character itself.
    while (at < s.size() && static_cast<unsigned char>(s[at]) >= 0x20) ++at;
    reason =
        at < s.size() && (s[at] == '\n' || s[at] == '\r')
            ? "line break in a string (use \\n, or \\ at the end of the line)"
            : "control character in a string (write it as an escape)";
  } else if (has("surrogate")) {
    reason = "a \\u escape for half of a surrogate pair needs the other half";
  } else if (has("invalid number escape")) {
    reason = "decimal escapes are not allowed";
  } else if (has("octal escape is not allowed")) {
    reason = "\\0 followed by a digit";
  } else if (has("invalid hex escape")) {
    reason = "\\x needs two hex digits";
  } else if (has("invalid escaped sequence in string")) {
    reason = at + 1 < s.size() && s[at + 1] == 'u' ? "\\u needs four hex digits"
                                                   : msg;
  } else if (has("invalid UTF-8")) {
    reason = "invalid UTF-8";
  } else if (has("leading zero")) {
    at += 1;
    reason = "leading zeros are not allowed";
  } else if (has("no digit after sign") || has("no digit after decimal")) {
    at = ctx.inToken ? ctx.tokenStart : at;
    reason = "not a number";
  } else if (has("invalid hex number")) {
    at = s.find_first_of("xX", at) + 1;
    reason = "0x needs hex digits";
  } else if (err.code == YYJSON_READ_ERROR_UNEXPECTED_CONTENT) {
    reason = at > 0 && isBare(static_cast<unsigned char>(s[at - 1])) &&
                     numberish(s, scan(s, at).tokenStart)
                 ? "unexpected character after a number"
                 : "extra data after the value";
  } else if (has("expected ',' or ']'")) {
    reason = "expected ',' or ']'";
  } else if (has("expected ',' or '}'")) {
    reason = "expected ',' or '}'";
  } else if (has("unexpected character")) {
    reason = "unexpected character";
  }
  return errorAt(s, at, reason);
}

// The text yyjson is given: the source, padded as yyjson asks, less each
// backslash that stands before 'a' or 'e' inside a string. In JSON5 a
// backslash before a character with no escape of its own stands for that
// character, so "\a" is "a"; yyjson reads those two as C's BEL and ESC.
class Prepared {
 public:
  explicit Prepared(std::string_view source) {
    buffer_.reserve(source.size() + YYJSON_PADDING_SIZE);
    if (mayHaveLetterEscape(source))
      copyWithoutLetterEscapes(source);
    else
      buffer_.assign(source.begin(), source.end());
    length_ = buffer_.size();
    buffer_.resize(length_ + YYJSON_PADDING_SIZE, '\0');
  }

  char* data() noexcept { return buffer_.data(); }

  const char* data() const noexcept { return buffer_.data(); }

  std::size_t length() const noexcept { return length_; }

  // Where in the source the byte at `offset` of this text came from.
  std::size_t sourceOffset(std::size_t offset) const noexcept {
    std::size_t before = 0;
    while (before < dropped_.size() && dropped_[before] - before <= offset)
      ++before;
    return offset + before;
  }

 private:
  std::vector<char> buffer_;
  std::size_t length_ = 0;
  std::vector<std::size_t> dropped_;  // source offsets of dropped backslashes

  static bool mayHaveLetterEscape(std::string_view s) noexcept {
    for (std::size_t i = s.find('\\'); i != std::string_view::npos;
         i = s.find('\\', i + 1)) {
      if (i + 1 < s.size() && (s[i + 1] == 'a' || s[i + 1] == 'e')) return true;
    }
    return false;
  }

  static std::size_t commentEnd(std::string_view s, std::size_t start) {
    if (s[start + 1] == '*') {
      const std::size_t close = s.find("*/", start + 2);
      return close == std::string_view::npos ? s.size() : close + 2;
    }
    std::size_t i = start + 2;
    while (i < s.size() && s[i] != '\n' && s[i] != '\r' &&
           s.compare(i, 3, "\xe2\x80\xa8") != 0 &&
           s.compare(i, 3, "\xe2\x80\xa9") != 0)
      ++i;
    return i;
  }

  // Strings are followed, and comments stepped over, so that only a backslash
  // inside a string is dropped.
  void copyWithoutLetterEscapes(std::string_view s) {
    char quote = '\0';
    for (std::size_t i = 0; i < s.size();) {
      const char c = s[i];
      if (quote != '\0') {
        if (c == '\\' && i + 1 < s.size()) {
          if (s[i + 1] == 'a' || s[i + 1] == 'e')
            dropped_.push_back(i);
          else
            buffer_.push_back(c);
          buffer_.push_back(s[i + 1]);
          i += 2;
          continue;
        }
        if (c == quote) quote = '\0';
      } else if (c == '"' || c == '\'') {
        quote = c;
      } else if (c == '/' && i + 1 < s.size() &&
                 (s[i + 1] == '/' || s[i + 1] == '*')) {
        const std::size_t end = commentEnd(s, i);
        buffer_.insert(buffer_.end(), s.begin() + i, s.begin() + end);
        i = end;
        continue;
      }
      buffer_.push_back(c);
      ++i;
    }
  }
};

class Converter {
 public:
  Converter(std::string_view source, const Prepared& text)
      : source_(source), text_(text) {}

  std::expected<PList, PListError> run(yyjson_val* root) {
    std::optional<PList> value = convert(root, 0);
    if (!value) return std::unexpected(std::move(error_));
    return std::move(*value);
  }

 private:
  std::string_view source_;
  const Prepared& text_;
  PListError error_{""};
  bool failed_ = false;

  static std::string_view stringOf(yyjson_val* v) {
    return {yyjson_get_str(v), yyjson_get_len(v)};
  }

  // The source offset of the character before a string or key: its opening
  // quote, when it has one. Strings are read in place, so each still starts
  // where it did in the text yyjson was given.
  std::size_t openingOf(yyjson_val* str) const {
    const std::size_t start =
        static_cast<std::size_t>(yyjson_get_str(str) - text_.data());
    return text_.sourceOffset(start == 0 ? 0 : start - 1);
  }

  // A key as the dict stores it. Where a wide space (NBSP, U+3000 and the
  // like) stands in front of the ':', yyjson reads an unquoted key with nothing
  // in it; only a quoted key can be empty.
  std::optional<std::string_view> keyOf(yyjson_val* key) {
    const std::string_view k = stringOf(key);
    if (!k.empty()) return k;
    const std::size_t opening = openingOf(key);
    if (source_[opening] == '"' || source_[opening] == '\'') return k;
    if (!failed_) {
      failed_ = true;
      error_ = errorAt(source_, opening + 1, "expected a key");
    }
    return std::nullopt;
  }

  std::nullopt_t fail(std::string_view reason) {
    if (!failed_) {
      failed_ = true;
      const Context ctx = scan(source_, source_.size());
      const std::optional<std::size_t> at =
          reason.starts_with("null") ? ctx.firstNull : ctx.firstTooDeep;
      error_ = at ? errorAt(source_, *at, reason)
                  : PListError{"JSON5 parse failed - " + std::string(reason)};
    }
    return std::nullopt;
  }

  // In-situ strings point into the buffer, one past their opening quote.
  std::nullopt_t failAtString(yyjson_val* str, std::string_view reason) {
    if (!failed_) {
      failed_ = true;
      error_ = errorAt(source_, openingOf(str), reason);
    }
    return std::nullopt;
  }

  std::optional<PList> convert(yyjson_val* v, unsigned depth) {
    switch (yyjson_get_type(v)) {
      case YYJSON_TYPE_BOOL:
        return PList(yyjson_get_bool(v));
      case YYJSON_TYPE_NUM:
        return number(v);
      case YYJSON_TYPE_STR:
        return PList(std::string(stringOf(v)));
      case YYJSON_TYPE_ARR:
        return array(v, depth + 1);
      case YYJSON_TYPE_OBJ:
        return object(v, depth + 1);
      case YYJSON_TYPE_RAW:
        return bigNumber(rawOf(v));
      case YYJSON_TYPE_NULL:
        return fail("null has no property-list equivalent");
      default:
        return fail("unexpected value");
    }
  }

  // BIGNUM_AS_RAW: an integer past 64 bits (decimal or hex) or a real past
  // double's range, as its source text.
  static std::string_view rawOf(yyjson_val* v) {
    return {yyjson_get_raw(v), yyjson_get_len(v)};
  }

  // An integer that fits 64 bits stays an integer (hex with leading zeros
  // comes this way); anything larger is a real.
  static PList bigNumber(std::string_view raw) {
    bool negative = false;
    if (!raw.empty() && (raw[0] == '-' || raw[0] == '+')) {
      negative = raw[0] == '-';
      raw.remove_prefix(1);
    }
    const bool hex =
        raw.size() > 2 && raw[0] == '0' && (raw[1] == 'x' || raw[1] == 'X');
    const std::string_view digits = hex ? raw.substr(2) : raw;
    std::uint64_t magnitude = 0;
    const std::from_chars_result whole = std::from_chars(
        digits.data(), digits.data() + digits.size(), magnitude, hex ? 16 : 10);
    if (whole.ec == std::errc() && whole.ptr == digits.data() + digits.size())
      return integer(negative, magnitude);
    double value = 0;
    if (hex) {
      for (const char c : digits)
        value = value * 16 + plist_detail::json5HexValue(c);
    } else {
      // yyjson's own number reader, without the flag that handed the text
      // over: past double's range it answers infinity. (std::from_chars
      // leaves the value alone there in some standard libraries.)
      const std::string text(digits);
      yyjson_val number{};
      if (yyjson_read_number(text.c_str(), &number,
                             YYJSON_READ_JSON5 & ~YYJSON_READ_BIGNUM_AS_RAW,
                             nullptr, nullptr) != nullptr &&
          yyjson_is_num(&number)) {
        value = yyjson_get_num(&number);
      } else {
        value = std::numeric_limits<double>::infinity();
      }
    }
    return PList(negative ? -value : value);
  }

  static PList integer(bool negative, std::uint64_t magnitude) {
    constexpr auto kMax =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (!negative) {
      if (magnitude <= kMax)
        return PList::signedInteger(static_cast<std::int64_t>(magnitude));
      return PList::unsignedInteger(magnitude);
    }
    if (magnitude <= kMax)
      return PList::signedInteger(-static_cast<std::int64_t>(magnitude));
    if (magnitude == kMax + 1)
      return PList::signedInteger(std::numeric_limits<std::int64_t>::min());
    return PList(-static_cast<double>(magnitude));
  }

  static PList number(yyjson_val* v) {
    switch (yyjson_get_subtype(v)) {
      case YYJSON_SUBTYPE_SINT:
        return PList::signedInteger(yyjson_get_sint(v));
      case YYJSON_SUBTYPE_UINT:
        return integer(false, yyjson_get_uint(v));
      default: {
        // -NaN reads as NaN: a property list has one NaN.
        const double d = yyjson_get_real(v);
        return PList(std::isnan(d) ? std::numeric_limits<double>::quiet_NaN()
                                   : d);
      }
    }
  }

  std::optional<PList> array(yyjson_val* arr, unsigned depth) {
    if (depth > plist_detail::kJSON5MaxDepth)
      return fail("nesting deeper than 512 levels");
    PList::Array out;
    out.reserve(yyjson_arr_size(arr));
    std::size_t i = 0;
    std::size_t n = 0;
    yyjson_val* item = nullptr;
    yyjson_arr_foreach(arr, i, n, item) {
      std::optional<PList> value = convert(item, depth);
      if (!value) return std::nullopt;
      out.push_back(std::move(*value));
    }
    return PList(std::move(out));
  }

  std::optional<PList> object(yyjson_val* obj, unsigned depth) {
    if (depth > plist_detail::kJSON5MaxDepth)
      return fail("nesting deeper than 512 levels");
    PList::Dict dict;
    std::size_t i = 0;
    std::size_t n = 0;
    yyjson_val* key = nullptr;
    yyjson_val* val = nullptr;
    yyjson_val* first = nullptr;
    yyjson_obj_foreach(obj, i, n, key, val) {
      std::optional<PList> value = convert(val, depth);
      if (!value) return std::nullopt;
      const std::optional<std::string_view> k = keyOf(key);
      if (!k) return std::nullopt;
      if (dict.empty() && (*k == "$data" || *k == "$date")) first = val;
      dict.insert_or_assign(std::string(*k), std::move(*value));
    }
    if (dict.size() != 1) return PList(std::move(dict));
    const auto& [k, value] = *dict.begin();
    const std::string* text = value.template getIf<std::string>();
    if (text == nullptr) return PList(std::move(dict));
    if (k == "$data") {
      std::optional<Data> data = plist_detail::decodeStrictBase64(*text);
      if (!data) return failAtString(first, "$data is not base64");
      return PList(std::move(*data));
    }
    if (k == "$date") {
      const std::optional<double> date = plist_detail::parseJSON5Date(*text);
      if (!date)
        return failAtString(first, "$date is not YYYY-MM-DDTHH:MM:SSZ");
      return PList(PList::Date{*date});
    }
    return PList(std::move(dict));
  }
};

struct AlcFree {
  void operator()(yyjson_alc* alc) const noexcept { yyjson_alc_dyn_free(alc); }
};

struct MutDocFree {
  void operator()(yyjson_mut_doc* doc) const noexcept {
    yyjson_mut_doc_free(doc);
  }
};

// Builds the yyjson tree writeJSONPList writes. Every string is copied into
// the document, so the tree does not depend on the PList staying alive.
class JSONBuilder {
 public:
  JSONBuilder(yyjson_mut_doc* doc, JSONNonFinite nonFinite)
      : doc_(doc), nonFinite_(nonFinite) {}

  std::string error;

  yyjson_mut_val* build(const PList& v) {
    switch (v.type()) {
      case PList::Type::kString:
        return string(*v.getIf<std::string>());
      case PList::Type::kBool:
        return yyjson_mut_bool(doc_, *v.getIf<bool>());
      case PList::Type::kInteger: {
        const PList::Integer& i = *v.getIf<PList::Integer>();
        return i.isUnsigned ? yyjson_mut_uint(doc_, i.unsignedValue())
                            : yyjson_mut_sint(doc_, i.value);
      }
      case PList::Type::kReal: {
        // A single-precision real is written as the float it is ("0.55", not
        // the double nearest that float).
        const double d = *v.getIf<double>();
        if (v.isSinglePrecision() && std::isfinite(d))
          return yyjson_mut_float(doc_, static_cast<float>(d));
        return real(d);
      }
      case PList::Type::kData: {
        std::string base64;
        plist_detail::appendBase64(base64, *v.getIf<Data>());
        return tagged("$data", base64);
      }
      case PList::Type::kDate: {
        std::int64_t y;
        int mo, d, h, mi, s;
        plist_detail::breakDate(v.getIf<PList::Date>()->sinceReferenceDate, y,
                                mo, d, h, mi, s);
        return tagged("$date",
                      std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z", y, mo,
                                  d, h, mi, s));
      }
      case PList::Type::kArray: {
        yyjson_mut_val* array = yyjson_mut_arr(doc_);
        for (const PList& e : *v.getIf<PList::Array>()) {
          yyjson_mut_val* item = build(e);
          if (item == nullptr) return nullptr;
          yyjson_mut_arr_append(array, item);
        }
        return array;
      }
      case PList::Type::kDict: {
        const PList::Dict& dict = *v.getIf<PList::Dict>();
        if (dict.size() == 1) {
          const std::string& key = dict.begin()->first;
          if ((key == "$data" || key == "$date") &&
              dict.begin()->second.isString()) {
            error = "a dict whose only entry is a string under \"" + key +
                    "\" cannot be written as JSON (it would read back as " +
                    (key == "$data" ? "data)" : "a date)");
            return nullptr;
          }
        }
        yyjson_mut_val* object = yyjson_mut_obj(doc_);
        for (const auto& [key, value] : dict) {
          yyjson_mut_val* item = build(value);
          if (item == nullptr) return nullptr;
          yyjson_mut_obj_add(object, string(key), item);
        }
        return object;
      }
      case PList::Type::kNull:
        error = "null cannot be written as JSON";
        return nullptr;
      case PList::Type::kObject:
        error = "Class " + v.getIf<PList::Object>()->get()->className() +
                " does not support JSON writing";
        return nullptr;
    }
    return nullptr;
  }

 private:
  yyjson_mut_doc* doc_;
  JSONNonFinite nonFinite_;

  yyjson_mut_val* string(const std::string& s) {
    if (plist_detail::hasLoneSurrogate(utf8ToUtf16(s)))
      return yyjson_mut_strn(doc_, "", 0);
    return yyjson_mut_strncpy(doc_, s.data(), s.size());
  }

  yyjson_mut_val* real(double d) {
    if (std::isfinite(d) || nonFinite_ == JSONNonFinite::kAsLiteral)
      return yyjson_mut_real(doc_, d);
    return yyjson_mut_str(doc_, std::isnan(d) ? "NaN"
                                : d < 0       ? "-Infinity"
                                              : "Infinity");
  }

  yyjson_mut_val* tagged(const char* key, const std::string& text) {
    yyjson_mut_val* object = yyjson_mut_obj(doc_);
    yyjson_mut_obj_add(object, yyjson_mut_str(doc_, key),
                       yyjson_mut_strncpy(doc_, text.data(), text.size()));
    return object;
  }
};

}  // namespace

std::expected<Data, PListError> writeJSONPList(const PList& plist,
                                               JSONNonFinite nonFinite) {
  std::unique_ptr<yyjson_mut_doc, MutDocFree> doc(yyjson_mut_doc_new(nullptr));
  if (!doc) return std::unexpected(PListError{"out of memory"});
  JSONBuilder builder(doc.get(), nonFinite);
  yyjson_mut_val* root = builder.build(plist);
  if (root == nullptr) return std::unexpected(PListError{builder.error});
  yyjson_mut_doc_set_root(doc.get(), root);

  yyjson_write_flag flags =
      YYJSON_WRITE_PRETTY_TWO_SPACES | YYJSON_WRITE_NEWLINE_AT_END;
  if (nonFinite == JSONNonFinite::kAsLiteral)
    flags |= YYJSON_WRITE_ALLOW_INF_AND_NAN;
  // The text is the allocator's, and goes when it does.
  const std::unique_ptr<yyjson_alc, AlcFree> allocator(yyjson_alc_dyn_new());
  if (!allocator) return std::unexpected(PListError{"out of memory"});
  yyjson_write_err err{};
  std::size_t length = 0;
  const char* text =
      yyjson_mut_write_opts(doc.get(), flags, allocator.get(), &length, &err);
  if (text == nullptr) {
    return std::unexpected(PListError{std::string("JSON write failed - ") +
                                      (err.msg ? err.msg : "")});
  }
  return Data(text, length);
}

std::expected<PList, PListError> parseJSON5PList(std::string_view bytes) {
  // yyjson reads in place, in a writable, padded copy. That keeps each string
  // where it was, which is how an error in a $data or $date string finds its
  // position.
  Prepared text(bytes);
  yyjson_read_err err{};
  std::unique_ptr<yyjson_doc, DocFree> doc(
      yyjson_read_opts(text.data(), text.length(), kReadFlags, nullptr, &err));
  if (!doc) {
    err.pos = text.sourceOffset(err.pos);
    return std::unexpected(diagnose(bytes, err));
  }
  return Converter(bytes, text).run(yyjson_doc_get_root(doc.get()));
}

}  // namespace oo
