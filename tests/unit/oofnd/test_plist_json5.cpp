/*	test_plist_json5.cpp
        oo::parseJSON5PList (oofnd/PListJSON5.hpp), oo::writeJSON5PList
   (oofnd/PListWriting.hpp) and oo::loadPListFile (oofnd/PListFile.hpp): the
   JSON5 1.0.0 grammar (https://spec.json5.org) read into an oo::PList, the
   mapping rules in PListJSON5.hpp's header comment, the writer's round trip,
   and the rule that <name>.json5 stands in for <name>.plist. There is no
   GNUstep oracle for JSON5; the expectations are the spec's and the mapping
   rules'. meson test --suite oofnd-plist
*/

#include <gtest/gtest.h>

#include "oofnd/PListJSON5.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <expected>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "oofnd/PListFile.hpp"
#include "oofnd/PListWriting.hpp"
#include "plist_dump.hpp"

using namespace std::string_view_literals;

namespace {

std::string parsed(std::string_view json5) {
  std::expected<oo::PList, oo::PListError> r = oo::parseJSON5PList(json5);
  return r ? plist_dump::dump(*r) : "ERROR " + r.error().message;
}

std::string written(const oo::PList& plist) {
  std::expected<oo::Data, oo::PListError> r = oo::writeJSON5PList(plist);
  if (!r) return "ERROR " + r.error().message;
  return std::string(reinterpret_cast<const char*>(r->bytes()), r->length());
}

// Written, then read back: equal to the original.
bool roundTrips(const oo::PList& plist) {
  const std::string text = written(plist);
  std::expected<oo::PList, oo::PListError> back = oo::parseJSON5PList(text);
  return back && *back == plist;
}

oo::PList dict(std::vector<std::pair<std::string, oo::PList>> entries) {
  oo::PList::Dict d;
  for (auto& [k, v] : entries) d[k] = std::move(v);
  return oo::PList(std::move(d));
}

}  // namespace

// --- values ------------------------------------------------------------------

TEST(plist_json5, scalarsMapToTheirPListKinds) {
  EXPECT_EQ(parsed("true"), "B1");
  EXPECT_EQ(parsed("false"), "B0");
  EXPECT_EQ(parsed("\"text\""), "S\"text\"");
  EXPECT_EQ(parsed("'text'"), "S\"text\"");
  EXPECT_EQ(parsed("42"), "I42");
  EXPECT_EQ(parsed("-7"), "I-7");
  EXPECT_EQ(parsed("+7"), "I7");
  EXPECT_EQ(parsed("2.5"), "R2.5");
}

TEST(plist_json5, objectsAndArraysNest) {
  EXPECT_EQ(parsed("{a: 1, 'b': [true, 2.5, \"x\",], /* c */ c: {}}"),
              "{\"a\"=I1;\"b\"=[B1,R2.5,S\"x\"];\"c\"={};}");
  EXPECT_EQ(parsed("[]"), "[]");
  EXPECT_EQ(parsed("{}"), "{}");
  EXPECT_EQ(parsed("[[[]]]"), "[[[]]]");
  EXPECT_EQ(parsed("[1,]"), "[I1]");
  EXPECT_EQ(parsed("{a:1,}"), "{\"a\"=I1;}");
}

TEST(plist_json5, anArrayCanBeTheTopLevel) {
  // equipment.plist's shape: positional rows of mixed kinds.
  EXPECT_EQ(parsed("[[0, 2, \"Fuel\", \"EQ_FUEL\", {available_to_all: true}]]"),
              "[[I0,I2,S\"Fuel\",S\"EQ_FUEL\",{\"available_to_all\"=B1;}]]");
}

TEST(plist_json5, repeatedKeysKeepTheLast) {
  EXPECT_EQ(parsed("{a: 1, a: 2}"), "{\"a\"=I2;}");
}

TEST(plist_json5, nullIsAnError) {
  EXPECT_EQ(parsed("null"),
              "ERROR JSON5 parse failed at line 1, column 1 - null has no "
              "property-list equivalent");
  EXPECT_EQ(parsed("{a: null}"),
              "ERROR JSON5 parse failed at line 1, column 5 - null has no "
              "property-list equivalent");
  // A key may be spelled null.
  EXPECT_EQ(parsed("{null: 1}"), "{\"null\"=I1;}");
}

// --- keys --------------------------------------------------------------------

TEST(plist_json5, keysMayBeIdentifiersOrStrings) {
  EXPECT_EQ(parsed("{$a_1: 1, _b: 2, \"0 0\": 3, 'adder-player': 4}"),
              "{\"$a_1\"=I1;\"0 0\"=I3;\"_b\"=I2;\"adder-player\"=I4;}");
  EXPECT_EQ(parsed("{true: 1, Infinity: 2}"),
              "{\"Infinity\"=I2;\"true\"=I1;}");
  EXPECT_EQ(parsed("{\\u0061b: 1}"), "{\"ab\"=I1;}");
  EXPECT_EQ(parsed("{caf\xc3\xa9: 1}"), "{\"caf\\u00E9\"=I1;}");
}

TEST(plist_json5, badKeysAreErrors) {
  EXPECT_EQ(parsed("{1a: 1}"),
              "ERROR JSON5 parse failed at line 1, column 2 - expected a key");
  EXPECT_EQ(parsed("{a-b: 1}"),
              "ERROR JSON5 parse failed at line 1, column 3 - expected ':' "
              "after a key");
  EXPECT_EQ(parsed("{a 1}"),
              "ERROR JSON5 parse failed at line 1, column 4 - expected ':' "
              "after a key");
  EXPECT_EQ(parsed("{\\x61: 1}"),
              "ERROR JSON5 parse failed at line 1, column 2 - only \\u "
              "escapes are allowed in a key");
}

// --- strings -----------------------------------------------------------------

TEST(plist_json5, stringEscapes) {
  EXPECT_EQ(parsed(R"("\b\f\n\r\t\v\0")"),
              "S\"\\u0008\\u000C\\u000A\\u000D\\u0009\\u000B\\u0000\"");
  EXPECT_EQ(parsed(R"("\'\"\\\/\q")"), "S\"'\\\"\\\\/q\"");
  EXPECT_EQ(parsed(R"("\x41\u00e9")"), "S\"A\\u00E9\"");
  EXPECT_EQ(parsed(R"('it\'s "quoted"')"), "S\"it's \\\"quoted\\\"\"");
}

TEST(plist_json5, surrogateEscapesPairOrAreAnError) {
  EXPECT_EQ(parsed(R"("\uD83D\uDE00")"), "S\"\\uD83D\\uDE00\"");
  EXPECT_EQ(parsed(R"("\uD83D")"),
              "ERROR JSON5 parse failed at line 1, column 2 - a \\u escape for "
              "half of a surrogate pair needs the other half");
  EXPECT_EQ(parsed(R"("\uDE00\uD83D")"),
              "ERROR JSON5 parse failed at line 1, column 2 - a \\u escape for "
              "half of a surrogate pair needs the other half");
  EXPECT_EQ(parsed(R"("\uD83Dx")"),
              "ERROR JSON5 parse failed at line 1, column 2 - a \\u escape for "
              "half of a surrogate pair needs the other half");
}

TEST(plist_json5, lineContinuations) {
  EXPECT_EQ(parsed("\"a\\\nb\""), "S\"ab\"");
  EXPECT_EQ(parsed("\"a\\\r\nb\""), "S\"ab\"");
  EXPECT_EQ(parsed("\"a\\\rb\""), "S\"ab\"");
  EXPECT_EQ(parsed("\"a\\\xe2\x80\xa8" "b\""), "S\"ab\"");
  // U+2028 and U+2029 may appear unescaped.
  EXPECT_EQ(parsed("\"a\xe2\x80\xa9" "b\""), "S\"a\\u2029b\"");
}

TEST(plist_json5, badStringsAreErrors) {
  EXPECT_EQ(parsed("\"a\nb\""),
              "ERROR JSON5 parse failed at line 1, column 3 - line break in a "
              "string (use \\n, or \\ at the end of the line)");
  EXPECT_EQ(parsed("\"abc"),
              "ERROR JSON5 parse failed at line 1, column 1 - unterminated "
              "string");
  EXPECT_EQ(parsed(R"("\1")"),
              "ERROR JSON5 parse failed at line 1, column 2 - decimal escapes "
              "are not allowed");
  EXPECT_EQ(parsed(R"("\01")"),
              "ERROR JSON5 parse failed at line 1, column 2 - \\0 followed by "
              "a digit");
  EXPECT_EQ(parsed(R"("\x4")"),
              "ERROR JSON5 parse failed at line 1, column 2 - \\x needs two "
              "hex digits");
  EXPECT_EQ(parsed(R"("\u12g4")"),
              "ERROR JSON5 parse failed at line 1, column 2 - \\u needs four "
              "hex digits");
  EXPECT_EQ(parsed("\"\xff\""),
              "ERROR JSON5 parse failed at line 1, column 2 - invalid UTF-8");
  EXPECT_EQ(parsed("\"\xc0\xaf\""),  // overlong '/'
              "ERROR JSON5 parse failed at line 1, column 2 - invalid UTF-8");
  EXPECT_EQ(parsed("\"\xed\xa0\x80\""),  // an encoded surrogate
              "ERROR JSON5 parse failed at line 1, column 2 - invalid UTF-8");
}

// --- numbers -----------------------------------------------------------------

TEST(plist_json5, integersAreSignedThenUnsignedThenReal) {
  EXPECT_EQ(parsed("9223372036854775807"), "I9223372036854775807");
  EXPECT_EQ(parsed("-9223372036854775808"), "I-9223372036854775808");
  EXPECT_EQ(parsed("9223372036854775808"), "U9223372036854775808");
  EXPECT_EQ(parsed("18446744073709551615"), "U18446744073709551615");
  EXPECT_EQ(parsed("18446744073709551616"), "R1.8446744073709552e+19");
  EXPECT_EQ(parsed("-9223372036854775809"), "R-9.2233720368547758e+18");
  EXPECT_EQ(parsed("-0"), "I0");
}

TEST(plist_json5, hexIntegers) {
  EXPECT_EQ(parsed("0x1F"), "I31");
  EXPECT_EQ(parsed("0XaB"), "I171");
  EXPECT_EQ(parsed("-0x10"), "I-16");
  EXPECT_EQ(parsed("0xFFFFFFFFFFFFFFFF"), "U18446744073709551615");
  EXPECT_EQ(parsed("0x10000000000000000"), "R1.8446744073709552e+19");
}

TEST(plist_json5, realsTakeEveryJSON5Spelling) {
  EXPECT_EQ(parsed(".5"), "R0.5");
  EXPECT_EQ(parsed("5."), "R5");
  EXPECT_EQ(parsed("-.5"), "R-0.5");
  EXPECT_EQ(parsed("1e3"), "R1000");
  EXPECT_EQ(parsed("1E-2"), "R0.01");
  EXPECT_EQ(parsed("2.5e+1"), "R25");
  EXPECT_EQ(parsed("0.0"), "R0");
  EXPECT_EQ(parsed("1e400"), "Rinf");
  EXPECT_EQ(parsed("1e-400"), "R0");
}

TEST(plist_json5, infinityAndNaN) {
  std::expected<oo::PList, oo::PListError> r = oo::parseJSON5PList("Infinity");
  EXPECT_TRUE(r && r->isReal() && std::isinf(r->doubleValue()) &&
           r->doubleValue() > 0);
  r = oo::parseJSON5PList("-Infinity");
  EXPECT_TRUE(r && r->isReal() && std::isinf(r->doubleValue()) &&
           r->doubleValue() < 0);
  r = oo::parseJSON5PList("+Infinity");
  EXPECT_TRUE(r && r->isReal() && r->doubleValue() > 0);
  r = oo::parseJSON5PList("NaN");
  EXPECT_TRUE(r && r->isReal() && std::isnan(r->doubleValue()));
  r = oo::parseJSON5PList("-NaN");
  EXPECT_TRUE(r && r->isReal() && std::isnan(r->doubleValue()));
}

TEST(plist_json5, badNumbersAreErrors) {
  EXPECT_EQ(parsed("01"),
              "ERROR JSON5 parse failed at line 1, column 2 - leading zeros "
              "are not allowed");
  EXPECT_EQ(parsed("."),
              "ERROR JSON5 parse failed at line 1, column 1 - not a number");
  EXPECT_EQ(parsed("-"),
              "ERROR JSON5 parse failed at line 1, column 1 - not a number");
  EXPECT_EQ(parsed("1e"),
              "ERROR JSON5 parse failed at line 1, column 3 - an exponent "
              "needs digits");
  EXPECT_EQ(parsed("0x"),
              "ERROR JSON5 parse failed at line 1, column 3 - 0x needs hex "
              "digits");
  EXPECT_EQ(parsed("12abc"),
              "ERROR JSON5 parse failed at line 1, column 3 - unexpected "
              "character after a number");
  EXPECT_EQ(parsed("Infinit"),
              "ERROR JSON5 parse failed at line 1, column 1 - not a number");
}

// --- whitespace and comments -------------------------------------------------

TEST(plist_json5, whitespaceAndCommentsAreSkipped) {
  EXPECT_EQ(parsed("// first\n{ /* inner */ a /* x */ : // tail\n 1 }\n// end"),
              "{\"a\"=I1;}");
  EXPECT_EQ(parsed("\t\v\f \xc2\xa0\xef\xbb\xbf\xe2\x80\x83\xe3\x80\x80 1"),
              "I1");
  EXPECT_EQ(parsed("1 // no newline at the end"), "I1");
  EXPECT_EQ(parsed("\xef\xbb\xbf{}"), "{}");  // a leading BOM
}

TEST(plist_json5, badDocumentsAreErrors) {
  EXPECT_EQ(parsed(""),
              "ERROR JSON5 parse failed at line 1, column 1 - empty document");
  EXPECT_EQ(parsed(" // only a comment"),
              "ERROR JSON5 parse failed at line 1, column 19 - empty document");
  EXPECT_EQ(parsed("1 2"),
              "ERROR JSON5 parse failed at line 1, column 3 - extra data "
              "after the value");
  EXPECT_EQ(parsed("/* open"),
              "ERROR JSON5 parse failed at line 1, column 1 - unterminated "
              "comment");
  EXPECT_EQ(parsed("["),
              "ERROR JSON5 parse failed at line 1, column 2 - unterminated "
              "array");
  EXPECT_EQ(parsed("{"),
              "ERROR JSON5 parse failed at line 1, column 2 - unterminated "
              "object");
  EXPECT_EQ(parsed("[1, 2"),
              "ERROR JSON5 parse failed at line 1, column 6 - unterminated "
              "array");
  EXPECT_EQ(parsed("[1 2]"),
              "ERROR JSON5 parse failed at line 1, column 4 - expected ',' or "
              "']'");
  EXPECT_EQ(parsed("{a: 1"),
              "ERROR JSON5 parse failed at line 1, column 6 - unterminated "
              "object");
  EXPECT_EQ(parsed("[,]"),
              "ERROR JSON5 parse failed at line 1, column 2 - unexpected "
              "character");
  EXPECT_EQ(parsed("[1,,]"),
              "ERROR JSON5 parse failed at line 1, column 4 - unexpected "
              "character");
  EXPECT_EQ(parsed("[undefined]"),
              "ERROR JSON5 parse failed at line 1, column 2 - unexpected "
              "character");
}

TEST(plist_json5, errorsCountLinesAndColumns) {
  EXPECT_EQ(parsed("{\n  a: 1,\n  b: ?\n}"),
              "ERROR JSON5 parse failed at line 3, column 6 - unexpected "
              "character");
  EXPECT_EQ(parsed("{\r\n  a: ?}"),
              "ERROR JSON5 parse failed at line 2, column 6 - unexpected "
              "character");
  EXPECT_EQ(parsed("[\r1,\xe2\x80\xa8?]"),
              "ERROR JSON5 parse failed at line 3, column 1 - unexpected "
              "character");
}

TEST(plist_json5, nestingIsLimited) {
  const std::string ok = std::string(512, '[') + std::string(512, ']');
  EXPECT_TRUE(oo::parseJSON5PList(ok).has_value());
  const std::string deep = std::string(513, '[') + std::string(513, ']');
  EXPECT_EQ(parsed(deep),
              "ERROR JSON5 parse failed at line 1, column 513 - nesting deeper "
              "than 512 levels");
  const std::string hostile(1000000, '{');
  EXPECT_TRUE(!oo::parseJSON5PList(hostile).has_value());
}

// --- $data and $date ---------------------------------------------------------

TEST(plist_json5, dataAndDateObjects) {
  EXPECT_EQ(parsed("{$data: \"AAEC\"}"), "D<000102>");
  EXPECT_EQ(parsed("{\"$data\": \"\"}"), "D<>");
  EXPECT_EQ(parsed("{$data: \"AA==\"}"), "D<00>");
  EXPECT_EQ(parsed("{$data: \"AAE=\"}"), "D<0001>");
  EXPECT_EQ(parsed("{$date: \"2001-01-01T00:00:00Z\"}"), "T0.000");
  EXPECT_EQ(parsed("{$date: \"2001-01-02T00:00:01Z\"}"), "T86401.000");
  EXPECT_EQ(parsed("{$date: \"2000-12-31T23:59:59Z\"}"), "T-1.000");
  // 1154 days and 12 hours.
  EXPECT_EQ(parsed("{$date: \"2004-02-29T12:00:00Z\"}"), "T99748800.000");
}

TEST(plist_json5, datesAgreeWithTheXMLReadersParser) {
  for (const char* s : {"2001-01-01T00:00:00Z", "1970-01-01T00:00:00Z",
                        "2004-02-29T12:34:56Z", "2100-12-31T23:59:59Z",
                        "1600-03-01T00:00:00Z", "0001-01-01T00:00:00Z"}) {
    const std::optional<double> mine = oo::plist_detail::parseJSON5Date(s);
    const std::optional<double> xml = oo::plist_detail::parseCalendarDate(s, true);
    EXPECT_TRUE(mine.has_value() && xml.has_value() && *mine == *xml);
  }
}

TEST(plist_json5, dataAndDateNeedExactlyOneStringEntry) {
  EXPECT_EQ(parsed("{$data: 1}"), "{\"$data\"=I1;}");
  EXPECT_EQ(parsed("{$data: \"AA==\", b: 1}"),
              "{\"$data\"=S\"AA==\";\"b\"=I1;}");
  EXPECT_EQ(parsed("{$other: \"x\"}"), "{\"$other\"=S\"x\";}");
}

TEST(plist_json5, badDataAndDatesAreErrors) {
  EXPECT_EQ(parsed("{$data: \"AAE\"}"),
              "ERROR JSON5 parse failed at line 1, column 9 - $data is not "
              "base64");
  EXPECT_EQ(parsed("{$data: \"AA=E\"}"),
              "ERROR JSON5 parse failed at line 1, column 9 - $data is not "
              "base64");
  EXPECT_EQ(parsed("{$data: \"A Q==\"}"),
              "ERROR JSON5 parse failed at line 1, column 9 - $data is not "
              "base64");
  EXPECT_EQ(parsed("{$date: \"2001-02-29T00:00:00Z\"}"),
              "ERROR JSON5 parse failed at line 1, column 9 - $date is not "
              "YYYY-MM-DDTHH:MM:SSZ");
  EXPECT_EQ(parsed("{$date: \"2001-01-01 00:00:00 +0000\"}"),
              "ERROR JSON5 parse failed at line 1, column 9 - $date is not "
              "YYYY-MM-DDTHH:MM:SSZ");
}

// --- the writer --------------------------------------------------------------

TEST(plist_json5, writerLayout) {
  EXPECT_EQ(written(dict({{"a", 1},
                            {"0 0", oo::PList::Array{oo::PList(true), 2.5}},
                            {"e", oo::PList::Dict{}}})),
              "{\n"
              "\t\"0 0\": [\n"
              "\t\ttrue,\n"
              "\t\t2.5,\n"
              "\t],\n"
              "\ta: 1,\n"
              "\te: {},\n"
              "}\n");
  EXPECT_EQ(written(oo::PList(oo::PList::Array{})), "[]\n");
}

TEST(plist_json5, writerScalars) {
  EXPECT_EQ(written(oo::PList(1.0)), "1.0\n");
  EXPECT_EQ(written(oo::PList(0.1)), "0.1\n");
  EXPECT_EQ(written(oo::PList(1e300)), "1e+300\n");
  EXPECT_EQ(written(oo::PList(-std::numeric_limits<double>::infinity())),
              "-Infinity\n");
  EXPECT_EQ(written(oo::PList(std::numeric_limits<double>::quiet_NaN())),
              "NaN\n");
  EXPECT_EQ(written(oo::PList::unsignedInteger(18446744073709551615ULL)),
              "18446744073709551615\n");
  EXPECT_EQ(written(oo::PList(std::string("q\"\\\n\x01\xc3\xa9"))),
              "\"q\\\"\\\\\\n\\x01\xc3\xa9\"\n");
  const std::uint8_t bytes[] = {0, 1, 2};
  EXPECT_EQ(written(oo::PList(oo::Data(bytes, 3))), "{$data: \"AAEC\"}\n");
  EXPECT_EQ(written(oo::PList(oo::PList::Date{86401.0})),
              "{$date: \"2001-01-02T00:00:01Z\"}\n");
}

TEST(plist_json5, writerRefusesWhatCannotReadBack) {
  EXPECT_EQ(written(oo::PList()), "ERROR null cannot be written as JSON5");
  EXPECT_EQ(written(dict({{"$data", "AA=="}})),
              "ERROR a dict whose only entry is a string under \"$data\" "
              "cannot be written as JSON5 (it would read back as data)");
  EXPECT_EQ(written(dict({{"$date", "x"}})),
              "ERROR a dict whose only entry is a string under \"$date\" "
              "cannot be written as JSON5 (it would read back as a date)");
  EXPECT_TRUE(roundTrips(dict({{"$data", 1}})));
  EXPECT_TRUE(roundTrips(dict({{"$data", "AA=="}, {"b", 1}})));
  // The reader refuses the escape for half of a surrogate pair.
  EXPECT_EQ(written(oo::PList(std::string("\xed\xa0\xbd"))),
              "ERROR a string with a lone UTF-16 surrogate cannot be written "
              "as JSON5");
  EXPECT_EQ(written(dict({{"\xed\xb8\x80 lone low", 1}})),
              "ERROR a string with a lone UTF-16 surrogate cannot be written "
              "as JSON5");
  EXPECT_TRUE(roundTrips(oo::PList(std::string("\xf0\x9f\x98\x80"))));
}

TEST(plist_json5, writerRoundTrips) {
  const std::uint8_t bytes[] = {0xde, 0xad, 0xbe, 0xef, 0x00};
  const oo::PList tree = dict({
      {"strings", oo::PList::Array{"", "plain", "with space", "tab\there",
                                   "caf\xc3\xa9", "\xf0\x9f\x98\x80",
                                   "nul\0byte"sv}},
      {"numbers", oo::PList::Array{0, -1, oo::PList::signedInteger(INT64_MIN),
                                   oo::PList::unsignedInteger(UINT64_MAX), 0.5,
                                   -2.0, 1e-300, 123456789.125}},
      {"flags", oo::PList::Array{true, false}},
      {"blob", oo::Data(bytes, sizeof bytes)},
      {"when", oo::PList::Date{-31536000.0}},
      {"nested", dict({{"0 0", dict({{"x-y", oo::PList::Array{}}})}})},
      {"$keys", dict({{"$data", 5}, {"$date", oo::PList::Array{}}})},
  });
  EXPECT_TRUE(roundTrips(tree));
}

// --- <name>.json5 beside <name>.plist ----------------------------------------

namespace {

struct FakeFiles {
  std::map<std::string, std::string> files;
  std::vector<std::string> reads;

  std::optional<oo::Data> operator()(const std::string& path) {
    reads.push_back(path);
    auto it = files.find(path);
    if (it == files.end()) return std::nullopt;
    return oo::Data(it->second.data(), it->second.size());
  }
};

oo::PListFileLoad load(FakeFiles& fs, const std::string& path) {
  return oo::loadPListFile(path, [&](const std::string& p) { return fs(p); });
}

}  // namespace

TEST(plist_json5, json5PathForOnlyRenamesPlists) {
  EXPECT_TRUE(oo::json5PathFor("Config/shipdata.plist") ==
           std::optional<std::string>("Config/shipdata.json5"));
  EXPECT_TRUE(oo::json5PathFor("A.OXZ/Config/X.PList") ==
           std::optional<std::string>("A.OXZ/Config/X.json5"));
  EXPECT_TRUE(!oo::json5PathFor("save.oolite-save").has_value());
  EXPECT_TRUE(!oo::json5PathFor("shipdata.json5").has_value());
  EXPECT_TRUE(!oo::json5PathFor(".plist").has_value());
  EXPECT_TRUE(!oo::json5PathFor("dir/.plist").has_value());
}

TEST(plist_json5, aPlistAloneIsReadAsBefore) {
  FakeFiles fs{{{"c/e.plist", "( a )"}}, {}};
  oo::PListFileLoad r = load(fs, "c/e.plist");
  EXPECT_TRUE(!r.isJSON5);
  EXPECT_EQ(r.source, "c/e.plist");
  EXPECT_TRUE(r.plistData.has_value() && r.plistData->length() == 5);
  EXPECT_TRUE(fs.reads ==
           (std::vector<std::string>{"c/e.json5", "c/e.json", "c/e.plist"}));
}

TEST(plist_json5, aJSON5FileStandsInForItsPlist) {
  FakeFiles fs{{{"c/e.json5", "[1]"}}, {}};
  oo::PListFileLoad r = load(fs, "c/e.plist");
  EXPECT_TRUE(r.isJSON5);
  EXPECT_TRUE(!r.shadowedPlist);
  EXPECT_EQ(r.source, "c/e.json5");
  EXPECT_EQ(plist_dump::dump(r.plist), "[I1]");
  EXPECT_TRUE(!r.plistData.has_value());
}

TEST(plist_json5, bothPresentReadsTheJSON5AndSaysSo) {
  FakeFiles fs{{{"c/e.json5", "[1]"}, {"c/e.plist", "( 2 )"}}, {}};
  oo::PListFileLoad r = load(fs, "c/e.plist");
  EXPECT_TRUE(r.isJSON5);
  EXPECT_TRUE(r.shadowedPlist);
  EXPECT_EQ(plist_dump::dump(r.plist), "[I1]");
}

TEST(plist_json5, aBadJSON5FileIsAnErrorNotAFallback) {
  FakeFiles fs{{{"c/e.json5", "[1"}, {"c/e.plist", "( 2 )"}}, {}};
  oo::PListFileLoad r = load(fs, "c/e.plist");
  EXPECT_TRUE(r.isJSON5);
  EXPECT_TRUE(r.plist.isNull());
  EXPECT_TRUE(r.error.has_value() &&
           r.error->message ==
               "JSON5 parse failed at line 1, column 3 - unterminated array");
  EXPECT_TRUE(!r.plistData.has_value());
}

TEST(plist_json5, otherFilesAreReadAsTheyAre) {
  FakeFiles fs{{{"Saved/x.oolite-save", "{}"}}, {}};
  oo::PListFileLoad r = load(fs, "Saved/x.oolite-save");
  EXPECT_TRUE(!r.isJSON5);
  EXPECT_TRUE(r.plistData.has_value());
  EXPECT_TRUE(fs.reads == (std::vector<std::string>{"Saved/x.oolite-save"}));
  FakeFiles none;
  EXPECT_EQ(load(none, "c/missing.plist").source, "");
}

TEST(plist_json5, aJSON5PathIsReadAsJSON5) {
  EXPECT_TRUE(oo::isJSON5Path("Config/shipdata.json5"));
  EXPECT_TRUE(oo::isJSON5Path("AIs/X.JSON5"));
  EXPECT_TRUE(!oo::isJSON5Path("Config/shipdata.plist"));
  EXPECT_TRUE(!oo::isJSON5Path(".json5"));
  EXPECT_TRUE(!oo::isJSON5Path("dir/.json5"));

  FakeFiles fs{{{"AIs/n.json5", "{GLOBAL: {}}"}, {"AIs/bad.json5", "{"}}, {}};
  oo::PListFileLoad r = load(fs, "AIs/n.json5");
  EXPECT_TRUE(r.isJSON5);
  EXPECT_TRUE(!r.shadowedPlist);
  EXPECT_EQ(r.source, "AIs/n.json5");
  EXPECT_EQ(plist_dump::dump(r.plist), "{\"GLOBAL\"={};}");
  EXPECT_TRUE(fs.reads == (std::vector<std::string>{"AIs/n.json5"}));

  oo::PListFileLoad bad = load(fs, "AIs/bad.json5");
  EXPECT_TRUE(bad.isJSON5);
  EXPECT_TRUE(bad.error.has_value());
  EXPECT_TRUE(!bad.plistData.has_value());

  oo::PListFileLoad missing = load(fs, "AIs/missing.json5");
  EXPECT_TRUE(!missing.isJSON5);
  EXPECT_EQ(missing.source, "");
  EXPECT_TRUE(!missing.plistData.has_value());
}

TEST(plist_json5, existingPListPathPrefersTheJSON5) {
  const std::set<std::string> files = {"a/both.json5", "a/both.plist",
                                       "a/old.plist", "a/new.json5",
                                       "a/model.dat"};
  auto exists = [&](const std::string& p) { return files.contains(p); };
  EXPECT_TRUE(oo::existingPListPath("a/both.plist", exists) ==
           std::optional<std::string>("a/both.json5"));
  EXPECT_TRUE(oo::existingPListPath("a/old.plist", exists) ==
           std::optional<std::string>("a/old.plist"));
  EXPECT_TRUE(oo::existingPListPath("a/new.plist", exists) ==
           std::optional<std::string>("a/new.json5"));
  EXPECT_TRUE(oo::existingPListPath("a/new.json5", exists) ==
           std::optional<std::string>("a/new.json5"));
  EXPECT_TRUE(oo::existingPListPath("a/model.dat", exists) ==
           std::optional<std::string>("a/model.dat"));
  EXPECT_TRUE(!oo::existingPListPath("a/none.plist", exists).has_value());
  EXPECT_TRUE(!oo::existingPListPath("a/model.json5", exists).has_value());
}

TEST(plist_json5, parsePListFileReadsEitherFormat) {
  FakeFiles fs{{{"c/old.plist", "{ a = 1; }"},
                {"c/new.json5", "{a: 1}"},
                {"c/bad.json5", "{a: }"},
                {"c/bad.plist", "{ a = ; }"}},
               {}};
  auto parse = [&](const std::string& path) {
    return oo::parsePListFile(path,
                              [&](const std::string& p) { return fs(p); });
  };
  std::expected<oo::PList, oo::PListError> old = parse("c/old.plist");
  EXPECT_TRUE(old.has_value() && plist_dump::dump(*old) == "{\"a\"=S\"1\";}");
  std::expected<oo::PList, oo::PListError> json5 = parse("c/new.plist");
  EXPECT_TRUE(json5.has_value() && plist_dump::dump(*json5) == "{\"a\"=I1;}");
  std::expected<oo::PList, oo::PListError> none = parse("c/none.plist");
  EXPECT_TRUE(none.has_value() && none->isNull());
  EXPECT_TRUE(!parse("c/bad.plist").has_value());
  EXPECT_TRUE(!parse("c/bad.json5").has_value());
}

// --- <name>.json where <name>.plist is asked for -----------------------------

TEST(plist_json5, aJSONFileStandsInWhereThereIsNoPlist) {
  FakeFiles fs{{{"c/e.json", "[1]"}}, {}};
  oo::PListFileLoad r = load(fs, "c/e.plist");
  EXPECT_TRUE(r.isJSON5);
  EXPECT_TRUE(!r.shadowedPlist);
  EXPECT_EQ(r.source, "c/e.json");
  EXPECT_EQ(plist_dump::dump(r.plist), "[I1]");
  EXPECT_TRUE(!r.plistData.has_value());
  EXPECT_TRUE(fs.reads ==
           (std::vector<std::string>{"c/e.json5", "c/e.json", "c/e.plist"}));
}

TEST(plist_json5, aJSONFileIsReadBeforeAPlist) {
  FakeFiles fs{{{"c/e.json", "[1]"}, {"c/e.plist", "( 2 )"}}, {}};
  oo::PListFileLoad r = load(fs, "c/e.plist");
  EXPECT_TRUE(r.isJSON5);
  EXPECT_TRUE(r.shadowedPlist);
  EXPECT_EQ(r.source, "c/e.json");
  EXPECT_EQ(plist_dump::dump(r.plist), "[I1]");
  EXPECT_TRUE(!r.plistData.has_value());
}

TEST(plist_json5, withAllThreeTheJSON5FileIsRead) {
  FakeFiles fs{
      {{"c/e.json5", "[5]"}, {"c/e.json", "[1]"}, {"c/e.plist", "( 2 )"}}, {}};
  oo::PListFileLoad r = load(fs, "c/e.plist");
  EXPECT_TRUE(r.isJSON5);
  EXPECT_TRUE(r.shadowedPlist);
  EXPECT_EQ(r.source, "c/e.json5");
  EXPECT_EQ(plist_dump::dump(r.plist), "[I5]");
}

TEST(plist_json5, aJSONFileIsReadAsJSON5) {
  EXPECT_TRUE(oo::isJSON5Path("Config/shipdata.json"));
  EXPECT_TRUE(oo::isJSON5Path("AIs/X.JSON"));
  EXPECT_TRUE(!oo::isJSON5Path(".json"));
  EXPECT_TRUE(!oo::isJSON5Path("dir/.json"));
  EXPECT_TRUE(oo::jsonPathFor("Config/shipdata.plist") ==
           std::optional<std::string>("Config/shipdata.json"));
  EXPECT_TRUE(!oo::jsonPathFor("shipdata.json").has_value());

  // Comments, a trailing comma, an unquoted key and a single-quoted string:
  // the same text reads the same under either name.
  const std::string text =
      "// a comment\n{ key: 'value', /* another */ list: [1, 0x10,], }\n";
  FakeFiles fs{{{"c/a.json", text}, {"c/b.json5", text}, {"c/bad.json", "{"}},
               {}};
  oo::PListFileLoad json = load(fs, "c/a.json");
  oo::PListFileLoad json5 = load(fs, "c/b.json5");
  EXPECT_TRUE(json.isJSON5);
  EXPECT_TRUE(!json.error.has_value());
  EXPECT_EQ(json.source, "c/a.json");
  EXPECT_EQ(plist_dump::dump(json.plist),
              "{\"key\"=S\"value\";\"list\"=[I1,I16];}");
  EXPECT_TRUE(json.plist == json5.plist);
  EXPECT_TRUE(fs.reads == (std::vector<std::string>{"c/a.json", "c/b.json5"}));

  // The same through the .plist name.
  oo::PListFileLoad byPlistName = load(fs, "c/a.plist");
  EXPECT_TRUE(byPlistName.isJSON5);
  EXPECT_TRUE(byPlistName.plist == json.plist);

  oo::PListFileLoad bad = load(fs, "c/bad.plist");
  EXPECT_TRUE(bad.isJSON5);
  EXPECT_TRUE(bad.plist.isNull());
  EXPECT_TRUE(bad.error.has_value());
}

TEST(plist_json5, existingPathFollowsTheSameOrder) {
  const auto in = [](std::vector<std::string> present) {
    return [present = std::move(present)](const std::string& p) {
      return std::find(present.begin(), present.end(), p) != present.end();
    };
  };
  EXPECT_TRUE(oo::existingPListPath("c/e.plist", in({"c/e.json"})) ==
           std::optional<std::string>("c/e.json"));
  EXPECT_TRUE(oo::existingPListPath("c/e.plist", in({"c/e.json", "c/e.plist"})) ==
           std::optional<std::string>("c/e.json"));
  EXPECT_TRUE(oo::existingPListPath("c/e.plist", in({"c/e.plist"})) ==
           std::optional<std::string>("c/e.plist"));
  EXPECT_TRUE(oo::existingPListPath(
               "c/e.plist", in({"c/e.json", "c/e.plist", "c/e.json5"})) ==
           std::optional<std::string>("c/e.json5"));
  EXPECT_TRUE(!oo::existingPListPath("c/e.plist", in({"c/other.json"})));
  // A file with another extension has no stand-in.
  EXPECT_TRUE(!oo::existingPListPath("c/e.oolite-save", in({"c/e.json"})));
}

// --- oo::writeJSONPList ------------------------------------------------------

namespace {

std::string writtenJSON(
    const oo::PList& plist,
    oo::JSONNonFinite nonFinite = oo::JSONNonFinite::kAsString) {
  std::expected<oo::Data, oo::PListError> r =
      oo::writeJSONPList(plist, nonFinite);
  if (!r) return "ERROR " + r.error().message;
  return std::string(reinterpret_cast<const char*>(r->bytes()), r->length());
}

// Written as JSON, then read back: equal to the original.
bool roundTripsAsJSON(
    const oo::PList& plist,
    oo::JSONNonFinite nonFinite = oo::JSONNonFinite::kAsString) {
  std::expected<oo::Data, oo::PListError> text =
      oo::writeJSONPList(plist, nonFinite);
  if (!text) return false;
  std::expected<oo::PList, oo::PListError> back =
      oo::parseJSON5PList(text->stringView());
  return back && *back == plist;
}

}  // namespace

TEST(plist_json5, jsonWriterLayout) {
  EXPECT_EQ(writtenJSON(dict({{"b", oo::PList::Array{true, 2.5, "x"}},
                                {"a", 1},
                                {"empty", oo::PList::Dict{}}})),
              "{\n"
              "  \"a\": 1,\n"
              "  \"b\": [\n"
              "    true,\n"
              "    2.5,\n"
              "    \"x\"\n"
              "  ],\n"
              "  \"empty\": {}\n"
              "}\n");
  EXPECT_EQ(writtenJSON(oo::PList("s")), "\"s\"\n");
  // A real keeps a fraction, so that it reads back as a real.
  EXPECT_EQ(writtenJSON(oo::PList(1.0)), "1.0\n");
  EXPECT_EQ(writtenJSON(oo::PList(-0.0)), "-0.0\n");
  EXPECT_EQ(writtenJSON(oo::PList::unsignedInteger(18446744073709551615ULL)),
              "18446744073709551615\n");
  const unsigned char bytes[] = {0x00, 0xff, 0x10};
  EXPECT_EQ(writtenJSON(oo::PList(oo::Data(bytes, 3))),
              "{\n  \"$data\": \"AP8Q\"\n}\n");
  EXPECT_EQ(writtenJSON(oo::PList(oo::PList::Date{0.0})),
              "{\n  \"$date\": \"2001-01-01T00:00:00Z\"\n}\n");
}

TEST(plist_json5, jsonWriterRoundTripsEveryType) {
  const unsigned char bytes[] = {1, 2, 3, 4, 5};
  const oo::PList tree = dict({
      {"strings",
       oo::PList::Array{"", "plain", "tab\there", "quote\"back\\slash",
                        "line\nbreak", "caf\xc3\xa9", "\xf0\x9f\x98\x80",
                        "nul\0byte"sv, "\x01\x1f\x7f"}},
      {"numbers",
       oo::PList::Array{0, -1, 1.0, -0.0, 2.5, 1e300, 5e-324, 0.1,
                        oo::PList::signedInteger(INT64_MIN),
                        oo::PList::signedInteger(INT64_MAX),
                        oo::PList::unsignedInteger(UINT64_MAX)}},
      {"flags", oo::PList::Array{true, false}},
      {"data", oo::PList(oo::Data(bytes, 5))},
      {"noData", oo::PList(oo::Data())},
      {"date", oo::PList(oo::PList::Date{725846400.0})},
      {"nested", dict({{"a b", oo::PList::Array{oo::PList::Array{}}},
                       {"", 1},
                       {"$data", 2},
                       {"$date", oo::PList::Dict{}}})},
  });
  EXPECT_TRUE(roundTripsAsJSON(tree));
  EXPECT_TRUE(roundTripsAsJSON(tree, oo::JSONNonFinite::kAsLiteral));
  EXPECT_TRUE(roundTripsAsJSON(oo::PList::Array{}));
  EXPECT_TRUE(roundTripsAsJSON(oo::PList("just a string")));
  EXPECT_TRUE(roundTripsAsJSON(dict({{"$data", "AA=="}, {"b", 1}})));
}

TEST(plist_json5, jsonWriterNonFiniteReals) {
  const oo::PList reals =
      oo::PList::Array{std::numeric_limits<double>::infinity(),
                       -std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()};
  // Strict JSON has no number for them: strings.
  EXPECT_EQ(writtenJSON(reals),
              "[\n  \"Infinity\",\n  \"-Infinity\",\n  \"NaN\"\n]\n");
  // Or the JSON5 words, which read back as the reals.
  EXPECT_EQ(writtenJSON(reals, oo::JSONNonFinite::kAsLiteral),
              "[\n  Infinity,\n  -Infinity,\n  NaN\n]\n");
  std::expected<oo::PList, oo::PListError> back = oo::parseJSON5PList(
      writtenJSON(reals, oo::JSONNonFinite::kAsLiteral));
  EXPECT_TRUE(back.has_value() && back->isArray() && back->count() == 3);
  if (back.has_value() && back->isArray() && back->count() == 3) {
    const oo::PList::Array& a = *back->getIf<oo::PList::Array>();
    EXPECT_TRUE(a[0] == oo::PList(std::numeric_limits<double>::infinity()));
    EXPECT_TRUE(a[1] == oo::PList(-std::numeric_limits<double>::infinity()));
    EXPECT_TRUE(a[2].getIf<double>() != nullptr &&
             std::isnan(*a[2].getIf<double>()));
  }
}

TEST(plist_json5, jsonWriterRefusesWhatCannotReadBack) {
  EXPECT_EQ(writtenJSON(oo::PList()), "ERROR null cannot be written as JSON");
  EXPECT_EQ(writtenJSON(dict({{"$data", "AA=="}})),
              "ERROR a dict whose only entry is a string under \"$data\" "
              "cannot be written as JSON (it would read back as data)");
  EXPECT_EQ(writtenJSON(oo::PList::Array{dict({{"$date", "x"}})}),
              "ERROR a dict whose only entry is a string under \"$date\" "
              "cannot be written as JSON (it would read back as a date)");
}

TEST(plist_json5, jsonWriterWritesALoneSurrogateStringEmpty) {
  // As the XML writer does: the string has no UTF-8 form.
  EXPECT_EQ(writtenJSON(oo::PList(std::string("\xed\xa0\xbd"))), "\"\"\n");
  EXPECT_EQ(writtenJSON(oo::PList::Array{"ok", "\xed\xb8\x80 lone low"}),
              "[\n  \"ok\",\n  \"\"\n]\n");
}

TEST(plist_json5, jsonWriterWritesSinglePrecisionRealsAsFloats) {
  const oo::PList single = oo::PList::singleReal(0.55f);
  EXPECT_TRUE(single.isSinglePrecision());
  EXPECT_EQ(writtenJSON(single), "0.55\n");
  EXPECT_EQ(writtenJSON(oo::PList(static_cast<double>(0.55f))),
              "0.550000011920929\n");
  // Either way the float reads back.
  std::expected<oo::PList, oo::PListError> back =
      oo::parseJSON5PList(writtenJSON(single));
  EXPECT_TRUE(back.has_value() && back->getIf<double>() != nullptr &&
           static_cast<float>(*back->getIf<double>()) == 0.55f);
  EXPECT_EQ(writtenJSON(oo::PList::singleReal(1.0f)), "1.0\n");
}

// --- a file whose name does not say what it holds (a saved game) -------------

TEST(plist_json5, aSaveIsJSONOrAPropertyListByWhatItHolds) {
  const oo::PList save = dict({{"ship_desc", "cobra3-player"},
                               {"credits", 1000},
                               {"fuel", 7.0},
                               {"missions", oo::PList::Array{"a", "b"}}});
  const auto read = [](std::string_view text, bool* json) {
    std::expected<oo::PList, oo::PListError> r =
        oo::parsePropertyListOrJSON(text, json);
    return r ? *r : oo::PList();
  };

  bool asJSON = false;
  EXPECT_TRUE(read(writtenJSON(save), &asJSON) == save);
  EXPECT_TRUE(asJSON);

  // What an older build wrote: an XML property list.
  std::expected<oo::Data, oo::PListError> xml = oo::writeXMLPList(save);
  EXPECT_TRUE(xml.has_value());
  if (xml.has_value()) {
    asJSON = true;
    EXPECT_EQ(plist_dump::dump(read(xml->stringView(), &asJSON)),
                plist_dump::dump(save));
    EXPECT_TRUE(!asJSON);
  }

  // An OpenStep property list is not JSON, and reads as what it is.
  asJSON = true;
  const oo::PList openStep =
      read("{ credits = 1000; ship_desc = \"cobra3-player\"; }", &asJSON);
  EXPECT_TRUE(!asJSON);
  EXPECT_TRUE(openStep.find("ship_desc") != nullptr &&
           *openStep.find("ship_desc") == oo::PList("cobra3-player"));

  // Neither: the property list parser's error.
  std::expected<oo::PList, oo::PListError> bad =
      oo::parsePropertyListOrJSON("{ credits = ");
  EXPECT_TRUE(!bad.has_value());
  EXPECT_TRUE(!bad.has_value() &&
           !bad.error().message.starts_with("JSON5 parse failed"));
  // A reading that fails still answers which reader it was.
  asJSON = true;
  (void)oo::parsePropertyListOrJSON("<plist", &asJSON);
  EXPECT_TRUE(!asJSON);
}
