/*	tests/component/test_deferred_calls.cpp
        A headless step fires every deferred call that is due, as the windowed
   frame loop does between two ticks (it wakes for each deadline and fires up
   to two a pass): ten calls due by the next step all run in that step, in
   the order they were scheduled.
   Run: tests/run.sh component --cpp -k deferred_calls
*/

#include <vector>

#include "GameController.h"
#include "oo_component.hpp"
#include "oo_test.hpp"

using oo::component::Game;

OO_TEST(every_due_deferred_call_runs_in_one_step) {
  Game game = Game::scenario(20260910);

  constexpr int kCalls = 10;
  std::vector<int> ran;
  for (int i = 0; i < kCalls; ++i) {
    oo::ScheduleDeferredCall([&ran, i] { ran.push_back(i); }, 0.001);
  }
  game.step();

  OO_CHECK_EQ(ran.size(), static_cast<std::size_t>(kCalls));
  for (std::size_t i = 0; i < ran.size(); ++i) {
    OO_CHECK_EQ(ran[i], static_cast<int>(i));
  }
  OO_COMPONENT_CHECK_NO_ERRORS(game);
}

OO_COMPONENT_MAIN()
