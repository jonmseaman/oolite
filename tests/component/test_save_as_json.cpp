/*	tests/component/test_save_as_json.cpp
        A saved game is written as JSON under its .oolite-save name and loads
   back; the standard scenario's save, an XML property list as older builds
   wrote every save, still loads (Game::docked starts from it).
   Run: tests/run.sh component --cpp -k save_as_json
*/

#include <filesystem>
#include <optional>
#include <string>

#include "PListParsing.h"
#include "PlayerEntity.h"
#include "oo_component.hpp"
#include "oo_test.hpp"
#include "oofnd/Data.hpp"
#include "oofnd/FileSystem.hpp"
#include "oofnd/PListJSON5.hpp"

using oo::component::Game;

namespace {

std::optional<std::string> Contents(const std::filesystem::path& file) {
  oo::fs::Result<oo::Data> data = oo::fs::readFile(file);
  if (!data) return std::nullopt;
  return data->toString();
}

}  // namespace

OO_TEST(a_saved_game_is_json_and_loads_back) {
  // Given a new commander, docked (loaded from the scenario's XML save)
  Game game = Game::docked(20260910);
  PlayerEntity* player = game.player();
  OO_CHECK(player != nullptr && player->isDocked());
  if (player == nullptr) return;

  // When the game is saved
  const std::filesystem::path first =
      Game::scratchDirectory() / "first.oolite-save";
  player->writePlayerToPath(first.generic_string());

  // Then the file is JSON holding the commander
  const std::optional<std::string> text = Contents(first);
  OO_CHECK(text.has_value() && text->starts_with("{\n  \""));
  if (!text.has_value()) return;
  const std::expected<oo::PList, oo::PListError> json =
      oo::parseJSON5PList(*text);
  OO_CHECK(json.has_value() && json->isDict() &&
           json->find("ship_desc") != nullptr);
  // And the game's own loader reads it as the same tree
  const oo::PList loaded = oo::PropertyListFromFile(first.generic_string());
  OO_CHECK(json.has_value() && loaded == *json);

  // When that save is loaded
  OO_CHECK(player->loadPlayerFromFile(first.generic_string(), false));
  OO_CHECK(player->isDocked());
  // And saved again
  const std::filesystem::path second =
      Game::scratchDirectory() / "second.oolite-save";
  player->writePlayerToPath(second.generic_string());

  // Then nothing was lost on the way: the two files are the same
  const std::optional<std::string> again = Contents(second);
  OO_CHECK(again.has_value());
  OO_CHECK(again == text);

  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

OO_COMPONENT_MAIN()
