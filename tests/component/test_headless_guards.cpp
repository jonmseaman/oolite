/*	tests/component/test_headless_guards.cpp
        Two edges of a headless game. Math.random, replaced by the seeded
   generator, throws a script error, and reads nothing, once that generator
   is cleared (OOJSSetHeadlessScripting with no seed after the engine
   started). A request to quit is recorded once: the first context is kept,
   so a test sees what asked first.
   Run: tests/run.sh component --cpp -k headless_guards
*/

#include <optional>
#include <string>

#include <gtest/gtest.h>

#include "GameController.h"
#include "OOJSEngineCore.h"
#include "oo_component.hpp"

using oo::component::Game;

TEST(headless_guards, math_random_throws_once_its_generator_is_cleared) {
  Game game = Game::scenario(20260910);
  EXPECT_TRUE(game.eval("Math.random()") < 1.0);

  OOJSSetHeadlessScripting(std::nullopt, 0.0);
  EXPECT_TRUE(game.evalBool(
      "(function(){ try { Math.random(); return false; }"
      " catch (e) { return true; } })()"));
}

TEST(headless_guards, the_first_quit_request_is_the_one_kept) {
  Game game = Game::current();
  GameController* controller = game.controller();
  controller->exitAppWithContext("first");
  controller->exitAppWithContext("second");
  EXPECT_TRUE(controller->exitRequested().has_value());
  EXPECT_TRUE(controller->exitRequested().value_or("") == std::string("first"));
}

OO_COMPONENT_MAIN()
