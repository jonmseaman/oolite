/*	tests/component/test_pause.cpp
        A paused headless game stands still, as the windowed game does (its
   frame updates the universe with a zero delta_t): game time and the player's
   position do not change while paused, a wait on game time ends instead of
   hanging, and the game moves again once resumed.
   Run: tests/run.sh component --cpp -k pause
*/

#include <chrono>

#include "GameController.h"
#include "OOMaths.h"
#include "PlayerEntity.h"
#include "oo_component.hpp"
#include "oo_test.hpp"
#include "oofnd/Defaults.hpp"

using namespace std::chrono_literals;
using oo::component::Game;

OO_TEST(a_paused_game_stands_still_and_moves_again_when_resumed) {
  Game game = Game::scenario(20260910);
  // Windows' EcoQoS would put a paused process at idle priority.
  oo::Defaults::standard().setBool("ecoqos", false);

  game.controller()->setGamePaused(true);
  const double pausedAt = game.time();
  const HPVector playerAt = game.player()->getPosition();
  game.simulate(1s);
  OO_CHECK_EQ(game.time(), pausedAt);
  const HPVector playerNow = game.player()->getPosition();
  OO_CHECK(playerNow.x == playerAt.x && playerNow.y == playerAt.y &&
           playerNow.z == playerAt.z);

  // Game time stands still, so the wait ends on its step limit.
  OO_CHECK(!game.simulateUntil([] { return false; }, 1s));
  game.simulateAtMost(1s);
  OO_CHECK_EQ(game.time(), pausedAt);

  game.controller()->setGamePaused(false);
  game.simulate(1s);
  OO_CHECK(game.time() > pausedAt + 0.9);
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

OO_COMPONENT_MAIN()
