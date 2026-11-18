/*	test_FeatureConfig.cpp
        Unit tests for oo::FeatureConfig (src/Core/FeatureConfig.h).

        It pins what the config reads from Resources/Config/features.plist:
   each switch's default, the plist key that turns it on, that a missing or
   malformed file gives the defaults, and that features() returns what was
   installed. Run: tests/run.sh unit
*/

#include <expected>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include <gtest/gtest.h>

#include "FeatureConfig.h"
#include "oofnd/Data.hpp"
#include "oofnd/FileSystem.hpp"
#include "oofnd/PList.hpp"
#include "oofnd/PListParsing.hpp"

namespace {

namespace fs = oo::fs;
using oo::FeatureConfig;
using oo::PList;

// A fresh, empty directory per test.
fs::Path scratch(const char* name) {
  std::error_code ec;
  fs::Path dir = std::filesystem::temp_directory_path(ec) /
                 "core-test-feature-config" / name;
  std::filesystem::remove_all(dir, ec);
  return dir;
}

fs::Path put(const fs::Path& file, const std::string& text) {
  EXPECT_TRUE(fs::createDirectories(file.parent_path()));
  EXPECT_TRUE(fs::writeFile(file, oo::Data::fromString(text)));
  return file;
}

PList dict(const char* key, PList value) {
  PList::Dict d;
  d[key] = std::move(value);
  return PList(std::move(d));
}

// The checkout's Resources/Config/features.plist: up from this source file,
// else up from the working directory.
fs::Path shippedFeaturesPlist() {
  std::error_code ec;
  const fs::Path relative =
      fs::Path("Resources") / "Config" / "features.plist";
  for (fs::Path start : {std::filesystem::absolute(__FILE__, ec).parent_path(),
                         std::filesystem::current_path(ec)}) {
    for (fs::Path dir = start; !dir.empty(); dir = dir.parent_path()) {
      if (std::filesystem::exists(dir / relative, ec)) return dir / relative;
      if (dir == dir.parent_path()) break;
    }
  }
  return {};
}

}  // namespace

TEST(FeatureConfig, defaultsAreOff) {
  EXPECT_TRUE(!FeatureConfig().IsDumpPlanetInfoEnabled());
}

TEST(FeatureConfig, fromPListReadsDumpPlanetInfo) {
  EXPECT_TRUE(FeatureConfig::FromPList(dict("dump-planet-info", PList(true)))
               .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromPList(dict("dump-planet-info", PList(false)))
                .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(FeatureConfig::FromPList(dict("dump-planet-info", PList("YES")))
               .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromPList(PList(PList::Dict{}))
                .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromPList(dict("other-key", PList(true)))
                .IsDumpPlanetInfoEnabled());
}

TEST(FeatureConfig, fromFileReadsAnOpenStepPList) {
  const fs::Path dir = scratch("openstep");
  EXPECT_TRUE(FeatureConfig::FromFile(
               put(dir / "on.plist", "{ \"dump-planet-info\" = YES; }"))
               .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromFile(
                put(dir / "off.plist", "{ \"dump-planet-info\" = NO; }"))
                .IsDumpPlanetInfoEnabled());
}

TEST(FeatureConfig, fromFileGivesTheDefaultsWhenItCannotRead) {
  const fs::Path dir = scratch("unreadable");
  EXPECT_TRUE(!FeatureConfig::FromFile(dir / "missing.plist")
                .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromFile(put(dir / "empty.plist", ""))
                .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromFile(put(dir / "garbage.plist", "{ = ;;; ("))
                .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromFile(put(dir / "array.plist", "(YES)"))
                .IsDumpPlanetInfoEnabled());
  EXPECT_TRUE(!FeatureConfig::FromFile(dir).IsDumpPlanetInfoEnabled());
}

TEST(FeatureConfig, shippedFileParsesAndIsOff) {
  const fs::Path shipped = shippedFeaturesPlist();
  EXPECT_TRUE(!shipped.empty());
  fs::Result<oo::Data> bytes = fs::readFile(shipped);
  EXPECT_TRUE(bytes.has_value());
  if (!bytes) return;
  std::expected<PList, oo::PListError> plist =
      oo::parsePropertyList(bytes->stringView());
  EXPECT_TRUE(plist.has_value() && plist->isDict());
  if (!plist) return;
  EXPECT_TRUE(plist->find("dump-planet-info") != nullptr);
  EXPECT_TRUE(!FeatureConfig::FromFile(shipped).IsDumpPlanetInfoEnabled());
}

TEST(FeatureConfig, featuresReturnsTheInstalledConfig) {
  EXPECT_TRUE(!oo::features().IsDumpPlanetInfoEnabled());
  oo::install_feature_config(
      FeatureConfig::FromPList(dict("dump-planet-info", PList(true))));
  EXPECT_TRUE(oo::features().IsDumpPlanetInfoEnabled());
  oo::install_feature_config(FeatureConfig());
  EXPECT_TRUE(!oo::features().IsDumpPlanetInfoEnabled());
}
