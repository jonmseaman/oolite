/*	tests/component/test_cache_as_json.cpp
        The data cache the running game holds is written as JSON, as
   Oolite-cache.json, and reads back; a property list cache an older build
   left beside it is not read and stays as it was.
   Run: tests/run.sh component --cpp -k cache_as_json
*/

#include <filesystem>
#include <string>

#include <gtest/gtest.h>

#include "CacheManager.h"
#include "oo_component.hpp"
#include "oofnd/Data.hpp"
#include "oofnd/FileSystem.hpp"
#include "oofnd/PListJSON5.hpp"
#include "oofnd/ResourcePaths.hpp"

using oo::component::Game;

TEST(cache_as_json, the_data_cache_is_written_as_json) {
  // Given a running game, whose start filled the cache
  Game game = Game::scenario(20260910);
  oo::CacheManager* cache = oo::CacheManager::sharedCache();
  EXPECT_TRUE(cache != nullptr);
  if (cache == nullptr) return;
  const std::filesystem::path directory =
      oo::ResourcePaths::current().cachesDirectory() / "org.aegidian.oolite";
  // And a cache file an older build left
  EXPECT_TRUE(oo::fs::createDirectories(directory));
  EXPECT_TRUE(oo::fs::writeFile(directory / "Oolite-cache.plist",
                             oo::Data::fromString("{}")));

  // When the cache is changed and flushed (a game that reads no add-ons does
  // not write its cache unless told to)
  cache->setAllowCacheWrites(true);
  cache->setPList(oo::PList("a value"), "a key", "test_cache_as_json");
  cache->flush();
  cache->finishOngoingFlush();

  // Then Oolite-cache.json holds it, as JSON
  const oo::fs::Result<oo::Data> data =
      oo::fs::readFile(directory / "Oolite-cache.json");
  EXPECT_TRUE(data.has_value());
  if (!data.has_value()) return;
  const std::expected<oo::PList, oo::PListError> json =
      oo::parseJSON5PList(data->stringView());
  EXPECT_TRUE(json.has_value() && json->isDict());
  if (!json.has_value() || !json->isDict()) return;
  const oo::PList* caches = json->find("caches");
  EXPECT_TRUE(caches != nullptr && caches->isDict());
  if (caches == nullptr) return;
  const oo::PList* mine = caches->find("test_cache_as_json");
  EXPECT_TRUE(mine != nullptr && mine->find("a key") != nullptr &&
           *mine->find("a key") == oo::PList("a value"));
  // And it holds the game's own caches, not only this test's
  EXPECT_TRUE(caches->count() > 2);
  // And its header: the game's version, and the byte-order tag as data
  EXPECT_TRUE(json->find("version") != nullptr &&
           json->find("version")->isString());
  EXPECT_TRUE(json->find("endian tag") != nullptr &&
           json->find("endian tag")->getIf<oo::Data>() != nullptr);
  // And the older file is as it was
  const oo::fs::Result<oo::Data> older =
      oo::fs::readFile(directory / "Oolite-cache.plist");
  EXPECT_TRUE(older.has_value() && older->stringView() == "{}");

  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

OO_COMPONENT_MAIN()
