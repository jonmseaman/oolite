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

#include <gtest/gtest.h>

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
  EXPECT_TRUE(fs::createDirectories(file.parent_path()));
  EXPECT_TRUE(fs::writeFile(file, oo::Data::fromString(text)));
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
    EXPECT_EQ(plist_dump::dump(a.object(key)), plist_dump::dump(b.object(key)));
    EXPECT_TRUE(a.stringForKey(key) == b.stringForKey(key));
    EXPECT_TRUE(a.arrayForKey(key) == b.arrayForKey(key));
    EXPECT_TRUE(a.dictionaryForKey(key) == b.dictionaryForKey(key));
    EXPECT_EQ(a.boolForKey(key), b.boolForKey(key));
    EXPECT_EQ(a.integerForKey(key), b.integerForKey(key));
    EXPECT_EQ(a.doubleForKey(key), b.doubleForKey(key));
    EXPECT_EQ(a.floatForKey(key), b.floatForKey(key));
  }
}

}  // namespace

TEST(defaults_json, aPropertyListAloneIsWrittenOutAsJSONAndLeftAsItWas) {
  // The answers the property list gives, from a directory that is never
  // migrated because the store is only read as the global domain there.
  const fs::Path reference = scratch("migrate-reference");
  put(reference / "NSGlobalDomain.plist", kOldSettings);
  const oo::Defaults fromPlist(reference, "oolite");

  const fs::Path dir = scratch("migrate");
  put(dir / "oolite.plist", kOldSettings);
  const oo::Defaults migrated(dir, "oolite");
  EXPECT_TRUE(migrated.migration().outcome == Outcome::kWritten);
  EXPECT_TRUE(migrated.migration().propertyList == dir / "oolite.plist");
  EXPECT_TRUE(migrated.migration().json == dir / "oolite.json");
  checkSameAnswers(migrated, fromPlist);

  // The .json holds every key, and reads the same as the property list did.
  const PList json = jsonTree(dir / "oolite.json");
  EXPECT_TRUE(json.isDict() && json.count() == 10);
  EXPECT_TRUE(contents(dir / "oolite.plist") ==
           std::optional<std::string>(kOldSettings));

  // The next start reads the .json, and migrates nothing.
  const oo::Defaults next(dir, "oolite");
  EXPECT_TRUE(next.migration().outcome == Outcome::kNone);
  checkSameAnswers(next, fromPlist);
  EXPECT_TRUE(contents(dir / "oolite.plist") ==
           std::optional<std::string>(kOldSettings));
}

TEST(defaults_json, withAJSONFileThePropertyListIsNotReadWrittenOrMigrated) {
  const fs::Path dir = scratch("json-present");
  put(dir / "oolite.plist", "{ a = fromPlist; onlyInPlist = 1; }");
  const std::string json = "{\n  \"a\": \"fromJSON\"\n}\n";
  put(dir / "oolite.json", json);
  oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(d.migration().outcome == Outcome::kNone);
  EXPECT_TRUE(d.stringForKey("a") == std::optional<std::string>("fromJSON"));
  EXPECT_TRUE(d.object("onlyInPlist").isNull());
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "oolite.json") == std::optional<std::string>(json));
  d.setObject("b", "new");
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"a\": \"fromJSON\",\n  \"b\": \"new\"\n}\n"));
  EXPECT_TRUE(contents(dir / "oolite.plist") ==
           std::optional<std::string>("{ a = fromPlist; onlyInPlist = 1; }"));
}

TEST(defaults_json, withNeitherFileOnlyTheJSONIsWritten) {
  const fs::Path dir = scratch("neither") / "GNUstep" / "Defaults";
  oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(d.migration().outcome == Outcome::kNone);
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(!fs::fileExists(dir / "oolite.json"));
  d.setBool("fullscreen", true);
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"fullscreen\": true\n}\n"));
  EXPECT_TRUE(!fs::fileExists(dir / "oolite.plist"));
}

TEST(defaults_json, aPropertyListThatDoesNotParseGivesDefaultsAndIsLeft) {
  const fs::Path dir = scratch("bad-plist");
  put(dir / "oolite.plist", "{ a = ; broken");
  oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(d.migration().outcome == Outcome::kUnreadable);
  EXPECT_TRUE(d.migration().propertyList == dir / "oolite.plist");
  EXPECT_TRUE(d.object("a").isNull());
  // Nothing is written from the bad data, at the start or by a synchronize
  // with nothing to save.
  EXPECT_TRUE(!fs::fileExists(dir / "oolite.json"));
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(!fs::fileExists(dir / "oolite.json"));
  EXPECT_TRUE(contents(dir / "oolite.plist") ==
           std::optional<std::string>("{ a = ; broken"));

  // A property list that is not a dictionary is as unreadable.
  const fs::Path other = scratch("array-plist");
  put(other / "oolite.plist", "( 1, 2 )");
  EXPECT_TRUE(oo::Defaults(other, "oolite").migration().outcome ==
           Outcome::kUnreadable);
  // An empty one holds no settings: nothing to write, nothing wrong.
  const fs::Path empty = scratch("empty-plist");
  put(empty / "oolite.plist", "{}");
  EXPECT_TRUE(oo::Defaults(empty, "oolite").migration().outcome ==
           Outcome::kNone);
  EXPECT_TRUE(!fs::fileExists(empty / "oolite.json"));
}

TEST(defaults_json, anInterruptedWriteIsIgnoredAndTheMigrationRunsAgain) {
  // What an atomic write leaves when it is cut short: the temporary file,
  // and no .json.
  const fs::Path dir = scratch("interrupted");
  put(dir / "oolite.plist", "{ a = kept; }");
  put(dir / "oolite.json.oofnd-tmp", "{\n  \"a\": \"ke");
  oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(d.migration().outcome == Outcome::kWritten);
  EXPECT_TRUE(d.stringForKey("a") == std::optional<std::string>("kept"));
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"a\": \"kept\"\n}\n"));
}

TEST(defaults_json, aJSONFileThatDoesNotParseReadsAsEmpty) {
  const fs::Path dir = scratch("bad-json");
  put(dir / "oolite.plist", "{ a = fromPlist; }");
  put(dir / "oolite.json", "{ \"a\": ");
  oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(d.migration().outcome == Outcome::kNone);
  EXPECT_TRUE(d.object("a").isNull());
  d.setObject("only", "v");
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"only\": \"v\"\n}\n"));
}

TEST(defaults_json, typedValuesReadTheSameFromJSONAsTheyWereSet) {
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
    EXPECT_TRUE(d.synchronize());
  }
  const oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(d.object("int") == PList(-29624));
  EXPECT_EQ(d.integerForKey("int"), -29624);
  EXPECT_EQ(d.doubleForKey("int"), -29624.0);
  EXPECT_TRUE(d.boolForKey("int"));
  EXPECT_TRUE(!d.stringForKey("int").has_value());
  EXPECT_EQ(d.integerForKey("big"), INT64_MIN);
  EXPECT_TRUE(d.object("yes") == PList(true));
  EXPECT_TRUE(d.boolForKey("yes") && !d.boolForKey("no"));
  EXPECT_EQ(d.integerForKey("yes"), 1);
  EXPECT_EQ(d.doubleForKey("double"), 0.1);
  EXPECT_EQ(d.floatForKey("float"), 0.55f);
  EXPECT_TRUE(d.stringForKey("string") == std::optional<std::string>("text"));
  EXPECT_TRUE(d.object("data") == PList(oo::Data(bytes, sizeof bytes)));
  EXPECT_TRUE(d.object("date") == PList(PList::Date{86401.0}));
  EXPECT_TRUE(d.dictionaryForKey("nested") ==
           PList(PList::Dict{{"n", PList(7)},
                             {"l", PList(PList::Array{true})}}));
}

TEST(defaults_json, infiniteAndNaNRealsAreWrittenAsStringsThatReadBackTheSame) {
  const fs::Path dir = scratch("non-finite");
  {
    oo::Defaults d(dir, "oolite");
    d.setDouble("inf", std::numeric_limits<double>::infinity());
    d.setDouble("ninf", -std::numeric_limits<double>::infinity());
    d.setDouble("nan", std::nan(""));
    EXPECT_TRUE(d.synchronize());
  }
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"inf\": \"Infinity\",\n  \"nan\": \"NaN\",\n"
               "  \"ninf\": \"-Infinity\"\n}\n"));
}

TEST(defaults_json, anEmptyDomainRemovesTheJSON) {
  const fs::Path dir = scratch("empty");
  put(dir / "oolite.json", "{ \"a\": 1, \"b\": 2 }");
  oo::Defaults d(dir, "oolite");
  d.removeObject("a");
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>("{\n  \"b\": 2\n}\n"));
  d.removeObject("b");
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(!fs::fileExists(dir / "oolite.json"));
}

TEST(defaults_json, anotherWritersKeysSurvive) {
  const fs::Path dir = scratch("merge");
  put(dir / "oolite.json", "{ \"mine\": 1 }");
  oo::Defaults d(dir, "oolite");
  d.setInteger("mine", 2);
  put(dir / "oolite.json", "{ \"mine\": 1, \"theirs\": [1, 2] }");
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"mine\": 2,\n  \"theirs\": [\n    1,\n    2\n  ]\n}\n"));
  EXPECT_TRUE(d.arrayForKey("theirs").isArray());
}

TEST(defaults_json, settingsNotYetInJSONAreWrittenWithTheNextChange) {
  // The .json could not be written when the store was made (here: it was
  // removed afterwards); a synchronize writes every setting, not only the
  // changed one.
  const fs::Path dir = scratch("late");
  put(dir / "oolite.plist", "{ a = kept; }");
  oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(fs::removeItem(dir / "oolite.json"));
  d.setObject("b", "new");
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "oolite.json") ==
           std::optional<std::string>(
               "{\n  \"a\": \"kept\",\n  \"b\": \"new\"\n}\n"));
}

TEST(defaults_json, theGlobalDomainIsJSONIfPresentElseThePropertyListAndNeverWritten) {
  const fs::Path dir = scratch("global");
  put(dir / "NSGlobalDomain.plist", "{ g = fromPlist; p = onlyPlist; }");
  {
    oo::Defaults d(dir, "oolite");
    EXPECT_TRUE(d.stringForKey("g") == std::optional<std::string>("fromPlist"));
    EXPECT_TRUE(d.migration().outcome == Outcome::kNone);
    d.setObject("x", "y");
    EXPECT_TRUE(d.synchronize());
    EXPECT_TRUE(!fs::fileExists(dir / "NSGlobalDomain.json"));
  }
  put(dir / "NSGlobalDomain.json", "{ \"g\": \"fromJSON\" }");
  oo::Defaults d(dir, "oolite");
  EXPECT_TRUE(d.stringForKey("g") == std::optional<std::string>("fromJSON"));
  EXPECT_TRUE(d.object("p").isNull());
  EXPECT_TRUE(d.synchronize());
  EXPECT_TRUE(contents(dir / "NSGlobalDomain.json") ==
           std::optional<std::string>("{ \"g\": \"fromJSON\" }"));
  EXPECT_TRUE(contents(dir / "NSGlobalDomain.plist") ==
           std::optional<std::string>("{ g = fromPlist; p = onlyPlist; }"));
}
