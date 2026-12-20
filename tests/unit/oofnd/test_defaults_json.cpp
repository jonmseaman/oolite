/*	test_defaults_json.cpp
        oo::Defaults keeps its settings in <domain>.json. A <domain>.plist from
   an earlier build is read where there is no .json, and its settings are
   written out as JSON when the store is made; the property list is never
   written or removed.
*/

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>

#include "oo_test.hpp"
#include "oofnd/Defaults.hpp"
#include "oofnd/PListJSON5.hpp"
#include "plist_dump.hpp"

namespace {

namespace fs = oo::fs;
using oo::PList;
using Outcome = oo::Defaults::Migration::Outcome;

// A fresh, empty directory per test.
fs::Path scratch(const char* name) {
  std::error_code ec;
  fs::Path dir = std::filesystem::temp_directory_path(ec) /
                 "oofnd-test-defaults-json" / name;
  std::filesystem::remove_all(dir, ec);
  return dir;
}

void put(const fs::Path& file, const std::string& text) {
  OO_CHECK(fs::createDirectories(file.parent_path()));
  OO_CHECK(fs::writeFile(file, oo::Data::fromString(text)));
}

std::optional<std::string> contents(const fs::Path& file) {
  fs::Result<oo::Data> d = fs::readFile(file);
  if (!d) return std::nullopt;
  return d->toString();
}

// The .json as a tree; null when it is missing or does not parse.
PList jsonTree(const fs::Path& file) {
  const std::optional<std::string> text = contents(file);
  if (!text) return PList();
  std::expected<PList, oo::PListError> parsed = oo::parseJSON5PList(*text);
  return parsed ? *parsed : PList();
}

// An earlier build's settings file: scalars as OpenStep text, a typed
// boolean, integer and real, a nested dictionary, an array, and data.
const char* const kOldSettings =
    "{ fullscreen = YES; \"volume_control\" = \"0.55\"; detailLevel = 3;\n"
    "  \"save-directory\" = \"C:/Games/Saves\"; typedBool = <*BY>;\n"
    "  typedInt = <*I7>; typedReal = <*R2.5>;\n"
    "  KeyConfigOverrides = { key_roll_left = ( { key = 80; mod1 = 0; } ); };\n"
    "  list = ( one, 2 ); blob = <deadbeef>; }";

const char* const kKeys[] = {
    "fullscreen", "volume_control", "detailLevel", "save-directory",
    "typedBool",  "typedInt",       "typedReal",   "KeyConfigOverrides",
    "list",       "blob",           "not-there"};

// Every getter's answer for every key of `a` is `b`'s. The objects are
// compared as dumped: a typed integer from a property list (<*I7>) is flagged
// unsigned and the same number from JSON is not, which no getter shows.
void checkSameAnswers(const oo::Defaults& a, const oo::Defaults& b) {
  for (const char* key : kKeys) {
    OO_CHECK_EQ(oo_test::dump(a.object(key)), oo_test::dump(b.object(key)));
    OO_CHECK(a.stringForKey(key) == b.stringForKey(key));
    OO_CHECK(a.arrayForKey(key) == b.arrayForKey(key));
    OO_CHECK(a.dictionaryForKey(key) == b.dictionaryForKey(key));
    OO_CHECK_EQ(a.boolForKey(key), b.boolForKey(key));
    OO_CHECK_EQ(a.integerForKey(key), b.integerForKey(key));
    OO_CHECK_EQ(a.doubleForKey(key), b.doubleForKey(key));
    OO_CHECK_EQ(a.floatForKey(key), b.floatForKey(key));
  }
}

}  // namespace

OO_TEST(aPropertyListAloneIsWrittenOutAsJSONAndLeftAsItWas) {
  // The answers the property list gives, from a directory that is never
  // migrated because the store is only read as the global domain there.
  const fs::Path reference = scratch("migrate-reference");
  put(reference / "NSGlobalDomain.plist", kOldSettings);
  const oo::Defaults fromPlist(reference, "oolite");

  const fs::Path dir = scratch("migrate");
  put(dir / "oolite.plist", kOldSettings);
  const oo::Defaults migrated(dir, "oolite");
  OO_CHECK(migrated.migration().outcome == Outcome::kWritten);
  OO_CHECK(migrated.migration().propertyList == dir / "oolite.plist");
  OO_CHECK(migrated.migration().json == dir / "oolite.json");
  checkSameAnswers(migrated, fromPlist);

  // The .json holds every key, and reads the same as the property list did.
  const PList json = jsonTree(dir / "oolite.json");
  OO_CHECK(json.isDict() && json.count() == 10);
  OO_CHECK(contents(dir / "oolite.plist") ==
           std::optional<std::string>(kOldSettings));

  // The next start reads the .json, and migrates nothing.
  const oo::Defaults next(dir, "oolite");
  OO_CHECK(next.migration().outcome == Outcome::kNone);
  checkSameAnswers(next, fromPlist);
  OO_CHECK(contents(dir / "oolite.plist") ==
           std::optional<std::string>(kOldSettings));
}

OO_TEST(withAJSONFileThePropertyListIsNotReadWrittenOrMigrated) {
  const fs::Path dir = scratch("json-present");
  put(dir / "oolite.plist", "{ a = fromPlist; onlyInPlist = 1; }");
  const std::string json = "{\n  \"a\": \"fromJSON\"\n}\n";
  put(dir / "oolite.json", json);
  oo::Defaults d(dir, "oolite");
  OO_CHECK(d.migration().outcome == Outcome::kNone);
  OO_CHECK(d.stringForKey("a") == std::optional<std::string>("fromJSON"));
  OO_CHECK(d.object("onlyInPlist").isNull());
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "oolite.json") == std::optional<std::string>(json));
  d.setObject("b", "new");
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"a\": \"fromJSON\",\n  \"b\": \"new\"\n}\n"));
  OO_CHECK(contents(dir / "oolite.plist") ==
           std::optional<std::string>("{ a = fromPlist; onlyInPlist = 1; }"));
}

OO_TEST(withNeitherFileOnlyTheJSONIsWritten) {
  const fs::Path dir = scratch("neither") / "GNUstep" / "Defaults";
  oo::Defaults d(dir, "oolite");
  OO_CHECK(d.migration().outcome == Outcome::kNone);
  OO_CHECK(d.synchronize());
  OO_CHECK(!fs::fileExists(dir / "oolite.json"));
  d.setBool("fullscreen", true);
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"fullscreen\": true\n}\n"));
  OO_CHECK(!fs::fileExists(dir / "oolite.plist"));
}

OO_TEST(aPropertyListThatDoesNotParseGivesDefaultsAndIsLeft) {
  const fs::Path dir = scratch("bad-plist");
  put(dir / "oolite.plist", "{ a = ; broken");
  oo::Defaults d(dir, "oolite");
  OO_CHECK(d.migration().outcome == Outcome::kUnreadable);
  OO_CHECK(d.migration().propertyList == dir / "oolite.plist");
  OO_CHECK(d.object("a").isNull());
  // Nothing is written from the bad data, at the start or by a synchronize
  // with nothing to save.
  OO_CHECK(!fs::fileExists(dir / "oolite.json"));
  OO_CHECK(d.synchronize());
  OO_CHECK(!fs::fileExists(dir / "oolite.json"));
  OO_CHECK(contents(dir / "oolite.plist") ==
           std::optional<std::string>("{ a = ; broken"));

  // A property list that is not a dictionary is as unreadable.
  const fs::Path other = scratch("array-plist");
  put(other / "oolite.plist", "( 1, 2 )");
  OO_CHECK(oo::Defaults(other, "oolite").migration().outcome ==
           Outcome::kUnreadable);
  // An empty one holds no settings: nothing to write, nothing wrong.
  const fs::Path empty = scratch("empty-plist");
  put(empty / "oolite.plist", "{}");
  OO_CHECK(oo::Defaults(empty, "oolite").migration().outcome ==
           Outcome::kNone);
  OO_CHECK(!fs::fileExists(empty / "oolite.json"));
}

OO_TEST(anInterruptedWriteIsIgnoredAndTheMigrationRunsAgain) {
  // What an atomic write leaves when it is cut short: the temporary file,
  // and no .json.
  const fs::Path dir = scratch("interrupted");
  put(dir / "oolite.plist", "{ a = kept; }");
  put(dir / "oolite.json.oofnd-tmp", "{\n  \"a\": \"ke");
  oo::Defaults d(dir, "oolite");
  OO_CHECK(d.migration().outcome == Outcome::kWritten);
  OO_CHECK(d.stringForKey("a") == std::optional<std::string>("kept"));
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"a\": \"kept\"\n}\n"));
}

OO_TEST(aJSONFileThatDoesNotParseReadsAsEmpty) {
  const fs::Path dir = scratch("bad-json");
  put(dir / "oolite.plist", "{ a = fromPlist; }");
  put(dir / "oolite.json", "{ \"a\": ");
  oo::Defaults d(dir, "oolite");
  OO_CHECK(d.migration().outcome == Outcome::kNone);
  OO_CHECK(d.object("a").isNull());
  d.setObject("only", "v");
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"only\": \"v\"\n}\n"));
}

OO_TEST(typedValuesReadTheSameFromJSONAsTheyWereSet) {
  const fs::Path dir = scratch("typed");
  const std::uint8_t bytes[] = {0xde, 0xad, 0xbe, 0xef};
  {
    oo::Defaults d(dir, "oolite");
    d.setInteger("int", -29624);
    d.setInteger("big", INT64_MIN);
    d.setBool("yes", true);
    d.setBool("no", false);
    d.setDouble("double", 0.1);
    d.setFloat("float", 0.55f);
    d.setObject("string", "text");
    d.setObject("data", PList(oo::Data(bytes, sizeof bytes)));
    d.setObject("date", PList(PList::Date{86401.0}));
    d.setObject("nested", PList(PList::Dict{{"n", PList(7)},
                                            {"l", PList(PList::Array{true})}}));
    OO_CHECK(d.synchronize());
  }
  const oo::Defaults d(dir, "oolite");
  OO_CHECK(d.object("int") == PList(-29624));
  OO_CHECK_EQ(d.integerForKey("int"), -29624);
  OO_CHECK_EQ(d.doubleForKey("int"), -29624.0);
  OO_CHECK(d.boolForKey("int"));
  OO_CHECK(!d.stringForKey("int").has_value());
  OO_CHECK_EQ(d.integerForKey("big"), INT64_MIN);
  OO_CHECK(d.object("yes") == PList(true));
  OO_CHECK(d.boolForKey("yes") && !d.boolForKey("no"));
  OO_CHECK_EQ(d.integerForKey("yes"), 1);
  OO_CHECK_EQ(d.doubleForKey("double"), 0.1);
  OO_CHECK_EQ(d.floatForKey("float"), 0.55f);
  OO_CHECK(d.stringForKey("string") == std::optional<std::string>("text"));
  OO_CHECK(d.object("data") == PList(oo::Data(bytes, sizeof bytes)));
  OO_CHECK(d.object("date") == PList(PList::Date{86401.0}));
  OO_CHECK(d.dictionaryForKey("nested") ==
           PList(PList::Dict{{"n", PList(7)},
                             {"l", PList(PList::Array{true})}}));
}

OO_TEST(infiniteAndNaNRealsAreWrittenAsStringsThatReadBackTheSame) {
  const fs::Path dir = scratch("non-finite");
  {
    oo::Defaults d(dir, "oolite");
    d.setDouble("inf", std::numeric_limits<double>::infinity());
    d.setDouble("ninf", -std::numeric_limits<double>::infinity());
    d.setDouble("nan", std::nan(""));
    OO_CHECK(d.synchronize());
  }
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"inf\": \"Infinity\",\n  \"nan\": \"NaN\",\n"
               "  \"ninf\": \"-Infinity\"\n}\n"));
}

OO_TEST(anEmptyDomainRemovesTheJSON) {
  const fs::Path dir = scratch("empty");
  put(dir / "oolite.json", "{ \"a\": 1, \"b\": 2 }");
  oo::Defaults d(dir, "oolite");
  d.removeObject("a");
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"b\": 2\n}\n"));
  d.removeObject("b");
  OO_CHECK(d.synchronize());
  OO_CHECK(!fs::fileExists(dir / "oolite.json"));
}

OO_TEST(anotherWritersKeysSurvive) {
  const fs::Path dir = scratch("merge");
  put(dir / "oolite.json", "{ \"mine\": 1 }");
  oo::Defaults d(dir, "oolite");
  d.setInteger("mine", 2);
  put(dir / "oolite.json", "{ \"mine\": 1, \"theirs\": [1, 2] }");
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"mine\": 2,\n  \"theirs\": [\n    1,\n    2\n  ]\n}\n"));
  OO_CHECK(d.arrayForKey("theirs").isArray());
}

OO_TEST(settingsNotYetInJSONAreWrittenWithTheNextChange) {
  // The .json could not be written when the store was made (here: it was
  // removed afterwards); a synchronize writes every setting, not only the
  // changed one.
  const fs::Path dir = scratch("late");
  put(dir / "oolite.plist", "{ a = kept; }");
  oo::Defaults d(dir, "oolite");
  OO_CHECK(fs::removeItem(dir / "oolite.json"));
  d.setObject("b", "new");
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"a\": \"kept\",\n  \"b\": \"new\"\n}\n"));
}

OO_TEST(theGlobalDomainIsJSONIfPresentElseThePropertyListAndNeverWritten) {
  const fs::Path dir = scratch("global");
  put(dir / "NSGlobalDomain.plist", "{ g = fromPlist; p = onlyPlist; }");
  {
    oo::Defaults d(dir, "oolite");
    OO_CHECK(d.stringForKey("g") == std::optional<std::string>("fromPlist"));
    OO_CHECK(d.migration().outcome == Outcome::kNone);
    d.setObject("x", "y");
    OO_CHECK(d.synchronize());
    OO_CHECK(!fs::fileExists(dir / "NSGlobalDomain.json"));
  }
  put(dir / "NSGlobalDomain.json", "{ \"g\": \"fromJSON\" }");
  oo::Defaults d(dir, "oolite");
  OO_CHECK(d.stringForKey("g") == std::optional<std::string>("fromJSON"));
  OO_CHECK(d.object("p").isNull());
  OO_CHECK(d.synchronize());
  OO_CHECK(contents(dir / "NSGlobalDomain.json") ==
           std::optional<std::string>("{ \"g\": \"fromJSON\" }"));
  OO_CHECK(contents(dir / "NSGlobalDomain.plist") ==
           std::optional<std::string>("{ g = fromPlist; p = onlyPlist; }"));
}

OO_TEST_MAIN()
