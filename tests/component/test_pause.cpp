/*	tests/component/test_pause.cpp
        A paused headless game stands still, as the windowed game does (its
   frame updates the universe with a zero delta_t): game time and the player's
   position do not change while paused, a wait on game time ends instead of
   hanging, and the game moves again once resumed.
   Run: tests/run.sh component --cpp -k pause
*/

#include <chrono>

#include <gtest/gtest.h>

#include "GameController.h"
#include "Maths.h"
#include "PlayerEntity.h"
#include "oo_component.hpp"
#include "oofnd/Defaults.hpp"

using namespace std::chrono_literals;
using oo::component::Game;

TEST(pause, a_paused_game_stands_still_and_moves_again_when_resumed) {
  Game game = Game::scenario(20260910);
  // Windows' EcoQoS would put a paused process at idle priority.
  oo::Defaults::standard().setBool("ecoqos", false);

  game.controller()->setGamePaused(true);
  const double pausedAt = game.time();
  const HPVector playerAt = game.player()->getPosition();
  game.simulate(1s);
  EXPECT_EQ(game.time(), pausedAt);
  const HPVector playerNow = game.player()->getPosition();
  EXPECT_TRUE(playerNow.x == playerAt.x && playerNow.y == playerAt.y &&
           playerNow.z == playerAt.z);

  // Game time stands still, so the wait ends on its step limit.
  EXPECT_TRUE(!game.simulateUntil([] { return false; }, 1s));
  game.simulateAtMost(1s);
  EXPECT_EQ(game.time(), pausedAt);

  game.controller()->setGamePaused(false);
  game.simulate(1s);
  EXPECT_TRUE(game.time() > pausedAt + 0.9);
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

OO_COMPONENT_MAIN()
