/*	test_plist_json5_differences.cpp
        Where oo::parseJSON5PList, which reads with yyjson, differs from the
   JSON5 1.0.0 text: what it refuses that JSON5 allows, what it accepts that
   JSON5 does not, and the places where yyjson alone would read something
   else and the reader keeps JSON5's meaning.
*/

#include <cmath>
#include <expected>
#include <string>
#include <string_view>

#include "oo_test.hpp"
#include "oofnd/PListJSON5.hpp"
#include "plist_dump.hpp"

namespace {

std::string parsed(std::string_view json5) {
  std::expected<oo::PList, oo::PListError> r = oo::parseJSON5PList(json5);
  return r ? oo_test::dump(*r) : "ERROR " + r.error().message;
}

double real(std::string_view json5) {
  std::expected<oo::PList, oo::PListError> r = oo::parseJSON5PList(json5);
  const double* d = r ? r->getIf<double>() : nullptr;
  return d != nullptr ? *d : 0.0;
}

}  // namespace

// --- refused, though JSON5 allows it ----------------------------------------

OO_TEST(aControlCharacterInAStringIsAnError) {
  OO_CHECK_EQ(parsed("\"a\tb\""),
              "ERROR JSON5 parse failed at line 1, column 3 - control "
              "character in a string (write it as an escape)");
  OO_CHECK_EQ(parsed(std::string("'a\x01") + "b'"),
              "ERROR JSON5 parse failed at line 1, column 3 - control "
              "character in a string (write it as an escape)");
  // The escapes still read.
  OO_CHECK_EQ(parsed(R"("a\tb")"), "S\"a\\u0009b\"");
}

OO_TEST(aWideSpaceInFrontOfAKeyIsAnError) {
  // NBSP, as an editor or a web page may indent with.
  OO_CHECK_EQ(parsed("{\xc2\xa0" "a: 1}"),
              "ERROR JSON5 parse failed at line 1, column 2 - only plain "
              "spaces, tabs and line breaks may stand in front of a key");
  OO_CHECK_EQ(parsed("{\n\xc2\xa0\xc2\xa0\"a\": 1}"),
              "ERROR JSON5 parse failed at line 2, column 3 - only plain "
              "spaces, tabs and line breaks may stand in front of a key");
  // Line separator and ideographic space.
  OO_CHECK_EQ(parsed("{\xe2\x80\xa8" "a: 1}"),
              "ERROR JSON5 parse failed at line 1, column 2 - only plain "
              "spaces, tabs and line breaks may stand in front of a key");
  OO_CHECK_EQ(parsed("{a: 1, \xe3\x80\x80: 2}"),
              "ERROR JSON5 parse failed at line 1, column 8 - expected a key");
  // Everywhere else a wide space is whitespace.
  OO_CHECK_EQ(parsed("\xc2\xa0[\xc2\xa0" "1,\xe3\x80\x80" "2\xc2\xa0]\xc2\xa0"),
              "[I1,I2]");
  OO_CHECK_EQ(parsed("{a\xc2\xa0:\xc2\xa0" "1\xc2\xa0}"), "{\"a\"=I1;}");
  // Quoted, or written as an escape, it is part of the key.
  OO_CHECK_EQ(parsed("{'\xc2\xa0" "a': 1}"), "{\"\\u00A0a\"=I1;}");
  OO_CHECK_EQ(parsed("{\\u00a0a: 1}"), "{\"\\u00A0a\"=I1;}");
  OO_CHECK_EQ(parsed("{'': 1}"), "{\"\"=I1;}");
}

// --- accepted, though JSON5 does not allow it -------------------------------

OO_TEST(infinityAndNaNInAnyCase) {
  OO_CHECK(std::isinf(real("infinity")) && real("infinity") > 0);
  OO_CHECK(std::isinf(real("INFINITY")));
  OO_CHECK(std::isinf(real("Inf")));
  OO_CHECK(std::isinf(real("-inf")) && real("-inf") < 0);
  OO_CHECK(std::isnan(real("nan")));
  OO_CHECK(std::isnan(real("NAN")));
  // The other literals are as JSON5 has them.
  OO_CHECK(parsed("True").starts_with("ERROR"));
  OO_CHECK(parsed("NULL").starts_with("ERROR"));
}

OO_TEST(bytesThatAreNotUtf8InAComment) {
  OO_CHECK_EQ(parsed("/* \xff */ 1"), "I1");
  OO_CHECK_EQ(parsed("// \xff\n1"), "I1");
  // In a string they are an error still.
  OO_CHECK_EQ(parsed("\"\xff\""),
              "ERROR JSON5 parse failed at line 1, column 2 - invalid UTF-8");
}

// --- kept as JSON5 has it, where yyjson alone reads something else ----------

OO_TEST(aBackslashBeforeAnOrdinaryLetterIsThatLetter) {
  // yyjson alone reads \a and \e as BEL and ESC.
  OO_CHECK_EQ(parsed(R"("\a\e")"), "S\"ae\"");
  OO_CHECK_EQ(parsed(R"('x\ay\\a\ez')"), "S\"xay\\\\aez\"");
  OO_CHECK_EQ(parsed("{k: \"\\a\", /* \\a */ j: '\\e' // \\e\n}"),
              "{\"j\"=S\"e\";\"k\"=S\"a\";}");
  // An error after one keeps its place in the source.
  OO_CHECK_EQ(parsed("[\"\\a\", null]"),
              "ERROR JSON5 parse failed at line 1, column 8 - null has no "
              "property-list equivalent");
  OO_CHECK_EQ(parsed("[\"\\a\", {$data: '\\a'}]"),
              "ERROR JSON5 parse failed at line 1, column 16 - $data is not "
              "base64");
  OO_CHECK_EQ(parsed("[\"\\a\" 1]"),
              "ERROR JSON5 parse failed at line 1, column 7 - expected ',' or "
              "']'");
  // In a key only \u is an escape.
  OO_CHECK(parsed("{\\a: 1}").starts_with("ERROR"));
}

OO_TEST(hexWithLeadingZerosIsStillAnInteger) {
  OO_CHECK_EQ(parsed("0x0FFFFFFFFFFFFFFFF"), "U18446744073709551615");
  OO_CHECK_EQ(parsed("0x00000000000000001"), "I1");
  OO_CHECK_EQ(parsed("-0x08000000000000000"), "I-9223372036854775808");
}

OO_TEST(negativeNaNIsNaN) {
  std::expected<oo::PList, oo::PListError> r = oo::parseJSON5PList("-NaN");
  OO_CHECK(r.has_value());
  const double* d = r ? r->getIf<double>() : nullptr;
  OO_CHECK(d != nullptr && std::isnan(*d) && !std::signbit(*d));
}

OO_TEST_MAIN()
