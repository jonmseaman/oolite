/*	tests/component/test_hangar_view.cpp
        The hangar screen: the player's ship in a station bay, the camera
   orbiting it. A new commander docked at the main station reaches it on the
   status key (status, hangar, manifest); it shows the ship and the bay as
   display models, the arrow keys turn the view and never take the camera
   through the floor or the ceiling, the status key leaves it and takes both
   models away, and docking from flight opens it.
   Run: tests/run.sh component -k hangar_view
*/

#include <chrono>
#include <cstddef>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "PlayerEntity.h"
#include "ShipEntity.h"
#include "Universe.h"
#include "oo_component.hpp"

using namespace std::chrono_literals;
using oo::component::Game;

namespace {

// The display models in the universe (demo ships), not the player.
std::vector<ShipEntity*> DisplayModels(const Game& game) {
  std::vector<ShipEntity*> models;
  for (const oo::EntityHold& entity : game.universe()->entityList()) {
    if (entity.get() == game.player()) continue;
    if (oo::EntityStatusOf(entity.get()) != oo::EntityStatus::kCockpitDisplay) continue;
    if (ShipEntity* ship = oo::ToShip(entity.get())) models.push_back(ship);
  }
  return models;
}

ShipEntity* HangarShip(const Game& game) {
  for (ShipEntity* model : DisplayModels(game)) {
    if (!model->hasPrimaryRole("oolite-hangar-bay")) return model;
  }
  return nullptr;
}

bool HasBay(const Game& game) {
  for (ShipEntity* model : DisplayModels(game)) {
    if (model->hasPrimaryRole("oolite-hangar-bay")) return true;
  }
  return false;
}

ShipEntity* Bay(const Game& game) {
  for (ShipEntity* model : DisplayModels(game)) {
    if (model->hasPrimaryRole("oolite-hangar-bay")) return model;
  }
  return nullptr;
}

// The camera's height over the bay floor. The camera is the view origin; the
// bay model's floor is its y = 0 plane, its ceiling 400 m up.
float CameraHeightOverFloor(const Game& game) {
  ShipEntity* bay = Bay(game);
  const Vector up = oo::VectorMultiplyMatrix(
      make_vector(0.0f, 1.0f, 0.0f), oo::MatrixForQuaternionRotation(bay->getOrientation()));
  const HPVector at = bay->getPosition();
  return -(static_cast<float>(at.x) * up.x + static_cast<float>(at.y) * up.y +
           static_cast<float>(at.z) * up.z);
}

bool SameOrientation(Quaternion a, Quaternion b) {
  return a.w == b.w && a.x == b.x && a.y == b.y && a.z == b.z;
}

}  // namespace

TEST(hangar_view, the_status_key_goes_status_hangar_manifest) {
  Game game = Game::docked(20261123);
  EXPECT_TRUE(game.player()->isDocked());
  EXPECT_EQ(game.screen(), std::string("GUI_SCREEN_STATUS"));
  const std::string status = game.keyForControl("key_gui_screen_status");
  OO_COMPONENT_PRESS_EXPECT(game, status, game.screen() == "GUI_SCREEN_HANGAR");
  OO_COMPONENT_PRESS_EXPECT(game, status, game.screen() == "GUI_SCREEN_MANIFEST");
  OO_COMPONENT_PRESS_EXPECT(game, status, game.screen() == "GUI_SCREEN_STATUS");
  // From any other screen the status key goes to the status screen, and one
  // more press to the hangar.
  const std::string market = game.keyForControl("key_gui_market");
  OO_COMPONENT_PRESS_EXPECT(game, market, game.screen() != "GUI_SCREEN_STATUS");
  OO_COMPONENT_PRESS_EXPECT(game, status, game.screen() == "GUI_SCREEN_STATUS");
  OO_COMPONENT_PRESS_EXPECT(game, status, game.screen() == "GUI_SCREEN_HANGAR");
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

TEST(hangar_view, the_hangar_shows_the_ship_and_the_bay) {
  Game game = Game::current();
  ASSERT_EQ(game.screen(), std::string("GUI_SCREEN_HANGAR"));
  EXPECT_TRUE(game.player()->getShowDemoShips());
  EXPECT_EQ(DisplayModels(game).size(), 2u);
  EXPECT_TRUE(HasBay(game));
  ASSERT_NE(HangarShip(game), nullptr);
  EXPECT_EQ(HangarShip(game)->getName().value_or(""),
            game.player()->getName().value_or("?"));
}

TEST(hangar_view, the_arrow_keys_turn_the_view) {
  Game game = Game::current();
  ShipEntity* ship = HangarShip(game);
  ASSERT_NE(ship, nullptr);
  const Quaternion before = ship->getOrientation();
  game.hold("left", [] { return false; }, 500ms);
  const Quaternion afterLeft = ship->getOrientation();
  EXPECT_FALSE(SameOrientation(before, afterLeft));
  game.hold("up", [] { return false; }, 500ms);
  EXPECT_FALSE(SameOrientation(afterLeft, ship->getOrientation()));
  // Still a hangar: the arrows do not leave the screen.
  EXPECT_EQ(game.screen(), std::string("GUI_SCREEN_HANGAR"));
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

TEST(hangar_view, the_camera_stays_between_floor_and_ceiling) {
  Game game = Game::current();
  ASSERT_NE(Bay(game), nullptr);
  EXPECT_GT(CameraHeightOverFloor(game), 0.0f);
  game.hold("down", [] { return false; }, 5s);
  EXPECT_GT(CameraHeightOverFloor(game), 0.0f);
  game.hold("up", [] { return false; }, 5s);
  EXPECT_GT(CameraHeightOverFloor(game), 0.0f);
  EXPECT_LT(CameraHeightOverFloor(game), 400.0f);
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

TEST(hangar_view, leaving_the_hangar_takes_its_models_away) {
  Game game = Game::current();
  const std::string status = game.keyForControl("key_gui_screen_status");
  OO_COMPONENT_PRESS_EXPECT(game, status, game.screen() == "GUI_SCREEN_MANIFEST");
  game.step(2);
  EXPECT_TRUE(DisplayModels(game).empty());
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

TEST(hangar_view, docking_from_flight_opens_the_hangar) {
  Game game = Game::current();
  const std::string launch = game.keyForControl("key_launch_ship");
  EXPECT_TRUE(game.hold(
      launch,
      [&] {
        return game.player()->status() == oo::EntityStatus::kInFlight &&
               game.universe()->breakPatternOver();
      },
      60s));
  EXPECT_TRUE(DisplayModels(game).empty());
  game.eval("system.mainStation.dockPlayer(), 0");
  EXPECT_TRUE(game.simulateUntil(
      [&] { return game.player()->isDocked() && game.screen() == "GUI_SCREEN_HANGAR"; },
      60s));
  EXPECT_EQ(game.screen(), std::string("GUI_SCREEN_HANGAR"));
  EXPECT_EQ(DisplayModels(game).size(), 2u);
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

OO_COMPONENT_MAIN()
