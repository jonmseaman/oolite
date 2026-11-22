/*

GameController.h

Main application controller class.

Oolite
Copyright (C) 2004-2013 Giles C Williams and contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
MA 02110-1301, USA.

*/

#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Foundation.h"
#include "FullScreenController.h"
#include "FunctionAttributes.h"
#include "Headless.h"
#include "MouseInteractionMode.h"
#include "oofnd/Object.hpp"
#include "oofnd/PList.hpp"

inline constexpr double MINIMUM_GAME_TICK = 0.25;
// * reduced from 0.5s for tgape * //

inline constexpr double MINIMUM_ANIMATION_TICK = 0.0041667;
// 1.0 / (desired framerate cap)

class MyOpenGLView;
class Universe;

namespace oo::ui {
class UiHost;
}  // namespace oo::ui

/*	The application controller: the class shell, its state and accessors;
   the frame loop and deferred calls; start-up, splash and progress messages,
        exit and the player file; the SDL full-screen members
        (end of GameController.cpp), the former FullScreen category.
*/
class GameController : public oo::Object {
 public:
  // The shared controller, made on first use; borrowed, never released.
  static GameController* sharedController();

  GameController();
  ~GameController() override;

  bool finishedLaunching();

  bool isGamePaused();
  void setGamePaused(bool value);

  /*
    Eco Quality of Service currently implemented only on Windows.
    It sets the game to low power consumption mode when it loses
    focus or is paused. When EcoQoS is active:
    - Windows schedules the appliation on more efficient CPU cores
    - The CPU is kept at a more efficient clock frequency

    On non-Windows platforms it is a no-op.
  */
  void setEcoQoS(bool efficiencyModeRequested);

  oo::MouseInteractionMode mouseInteractionMode();
  void setMouseInteractionMode(oo::MouseInteractionMode mode);
  // Chooses mouse control mode appropriately.
  void setMouseInteractionModeForFlight();
  void setMouseInteractionModeForUIWithMouseInteraction(bool interaction);

  ::MyOpenGLView* gameView();
  void setGameView(::MyOpenGLView* view);

#ifndef NDEBUG
  bool suppressClangStuff();
#endif

  // The frame loop.
  void performGameTick();

  // One simulation step: the game clock moves on by dt, then the universe
  // update, the restart check, the sound update and the frame callbacks, in
  // that order. The windowed frame calls it with the dt it measured, then
  // draws; a headless game calls it with its fixed step. While the game is
  // paused the universe is updated with 0 and no frame callback runs. It reads
  // no clock and draws nothing.
  void tick(double dt);

  // What the simulation reads as "now": the system clock, unless a headless
  // game installed a manual one.
  const oo::GameClock& clock() const { return _clock; }

  /*	For the game's code that must not make a controller as a side effect (a
     controller's constructor reseeds RANROT, which a unit test with no
     controller would notice): the shared controller's clock and observer if
     it exists, else the system clock and none.
  */
  static const oo::GameClock& currentClock();
  static oo::GameObserver* currentObserver();
  void startAnimationTimer();
  void stopAnimationTimer();

  /*	Fire whatever is due now, the game tick first, then one deferred call:
          what the run loop's -limitDateForMode: did for the game while its tick
     and deferred calls were run-loop timers. For code that must let the game
     tick while it blocks the frame loop (the OXZ download callback).
  */
  void fireDueTimers();

  /*	The deferred calls one pass of the frame loop fires: up to two that are
     due on the game's clock, in scheduling order.
  */
  void fireDueDeferredCalls();

  /*	Every deferred call due on the game's clock, in scheduling order: what
     the frame loop's passes between two ticks fire, as it wakes for each
     deadline. A headless stepper calls it after each tick(). A call that
     throws stays queued and ends this pass.
  */
  void fireAllDueDeferredCalls();

  // Start-up, splash and progress messages, exit, player file.
  void applicationDidFinishLaunching();

  /*	A game with no window: the steps of applicationDidFinishLaunching in its
     order, without the splash, the display modes, the expansion manager, the
     window, the sound device or the frame loop. The manual clock replaces the
     system's; every generator is seeded from options.seed. With
     options.startInFlight the standard scenario is loaded and the player
     launched, ticking at options.step until in flight. Returns when the game
     is ready for its first tick(); the caller steps it. Raises, with a
     message, if the options are inconsistent or a universe already exists.
     Call it on sharedController(), the controller the game's code reaches.
  */
  void startHeadless(const oo::HeadlessOptions& options);

  const oo::HeadlessOptions& headlessOptions() const { return _options; }

  // Told of each ship and world script event before the scripts run; null,
  // the default, in the windowed game. Not owned.
  oo::GameObserver* observer() const { return _observer; }

  void setObserver(oo::GameObserver* observer) { _observer = observer; }

  // What a headless game would have drawn and played.
  oo::PresentationRecord& presentation() { return _presentation; }

  void exitAppWithContext(const std::string& context);

  // Headless, a request to quit is recorded here (with the first request's
  // context) and not obeyed: the test that made the game decides when the
  // process ends.
  const std::optional<std::string>& exitRequested() const {
    return _exitRequested;
  }

  void exitAppCommandQ();
  // The part of the exit that does not end the process: joins the work
  // threads, writes the defaults and, without NDEBUG, runs the JavaScript
  // runtime's leak check. exitAppWithContext calls it; a headless test may,
  // once, as the last thing its game does (the scripts are gone after it).
  void shutDownForExit();

  // nullopt: no saved game to load (was nil).
  std::optional<std::string> playerFileToLoad();
  // kept only for a .oolite-save path
  void setPlayerFileToLoad(const std::string& filename);

  // nullopt: no save directory (was nil). A nullopt argument clears it and the
  // save-directory default, and the next playerFileDirectory() looks it up
  // again (as nil did; "" does not).
  std::optional<std::string> playerFileDirectory();
  void setPlayerFileDirectory(const std::optional<std::string>& filename);

  void loadPlayerIfRequired();

  void beginSplashScreen();
  void logProgress(const std::string& message);
#if OO_DEBUG
  // These take the formatted message, as do OO_DEBUG_PROGRESS /
  // OO_DEBUG_PUSH_PROGRESS below.
  void debugLogProgress(const std::string& message);
  void debugPushProgressMessage(const std::string& message);
  void debugPopProgressMessage();
#endif
  void endSplashScreen();

  void windowDidResize();

#if OOLITE_SDL
  // Full screen (SDL only): the former FullScreen
  // category. -displayModes is getDisplayModes(), as the state has a
  // displayModes.
  void setUpDisplayModes();  // internal use only
  void setFullScreenMode(bool fsm);
  void exitFullScreenMode();  // FIXME: should be setFullScreenMode(false)
  bool inFullScreenMode();
  bool setDisplayWidth(unsigned int d_width, unsigned int d_height,
                       unsigned int d_refresh);
  oo::PList findDisplayModeForWidth(
      unsigned int d_width, unsigned int d_height,
      unsigned int d_refresh);  // a mode dictionary; null: none
  oo::PList getDisplayModes();  // an array of mode dictionaries
  std::size_t indexOfCurrentDisplayMode();
  void pauseFullScreenModeToPerform(std::string_view selectorName,
                                    oo::Object* target);  // by name (was a SEL)
#endif

  // tests/unit/core/test_GameController.cpp reads and sets the state below.
  friend struct GameControllerTestAccess;

 private:
  // The interface layer for this run, injected into the view and the
  // universe: RmlUi's look when windowed with ui-look "modern" (or
  // -modern-ui), else the classic grid.
  void setUpUiHost(bool headless);

  // Internal: the state, read and written by the members above.

  std::shared_ptr<::MyOpenGLView>
      _gameView;  // was gameView, named like its getter
  // The interface layer (src/UI), given to the view and the universe. After
  // the view (it draws in the view's GL context) and before the universe (the
  // universe's screens hold views it made), so it is destroyed between them.
  std::unique_ptr<oo::ui::UiHost> _uiHost;
  std::unique_ptr<::Universe> _universe;  // the game's universe (UNIVERSE)

  oo::GameClock _clock;  // the system clock unless a headless game set one
  std::optional<std::string> _exitRequested;
  oo::HeadlessOptions _options;  // the windowed game's unless startHeadless
  oo::GameObserver* _observer = nullptr;  // not owned; null when windowed
  oo::PresentationRecord _presentation;   // a headless game's only
  double last_timeInterval = {};
  double delta_t = {};

  int my_mouse_x = {}, my_mouse_y = {};

  std::optional<std::string>
      // nullopt: not looked up yet, or none (was nil); named so
      // -playerFileDirectory's member can be playerFileDirectory()
      _playerFileDirectory;
  std::optional<std::string>
      // nullopt: none (was nil); named so -playerFileToLoad's member can be
      // playerFileToLoad()
      _playerFileToLoad;
  std::vector<std::string>
      // expansion folders opened with the application (Mac)
      expansionPathsToInclude;

  double _animationTimerInterval = {};

  double _splashStart = {};  // oo::date::monotonicSeconds() at start-up

  std::string pauseSelector = {};  // the selector's name; "" none
  // not retained, as before; never performed on SDL
  oo::Object* pauseTarget = {};

  bool gameIsPaused = {};

  oo::MouseInteractionMode _mouseMode = {};
  oo::MouseInteractionMode _resumeMode = {};

// Fullscreen mode stuff.
#if OOLITE_SDL
  NSRect fsGeometry = {};
  ::MyOpenGLView* switchView = {};

  oo::PList::Array
      displayModes;  // the usable screen modes, each a mode dictionary

  unsigned int width = {}, height = {};
  unsigned int refresh = {};
  bool fullscreen = {};
  oo::PList originalDisplayMode;    // a mode dictionary; null: none (was nil)
  oo::PList fullscreenDisplayMode;  // a mode dictionary; null: none (was nil)

  bool stayInFullScreenMode = {};
  bool _finishedLaunching = {};
#endif

 private:
  void doPerformGameTick();
  void performGameTickIfDue();
  void fireDueDeadlines();
  void runFrameLoop();

  // reason nullopt: none (was nil)
  void reportUnhandledStartupExceptionName(
      const std::string& name, const std::optional<std::string>& reason);
#if OO_DEBUG
  bool debugMessageTrackingIsOn();
  std::string debugMessageCurrentString();
#endif
};

/*	OOScheduleDeferredCall(call, delay): what Foundation's
   performer-after-delay did, for a C++ call. call() runs on the first
   frame-loop pass at least delay seconds from now (a delay <= 0 is 0.0001 s),
   after that pass's tick, and is destroyed after it (what it captures is kept
   alive until then, as the performer retained its target and argument). Due
   calls fire in the order they were scheduled, at most two per pass, as the run
   loop fired its timers. Main thread only: a call scheduled on another thread
        never fires, as a performer on that thread's never-run run loop did not.
   An OOException from it is caught and logged as the perform's was, and the
   call is then never destroyed, as the performer leaked its target.
*/
namespace oo {

void ScheduleDeferredCall(std::function<void()> call, double delay);

}  // namespace oo

#if OO_DEBUG
#define OO_DEBUG_PROGRESS(message) \
  ::GameController::sharedController()->debugLogProgress(message)
#define OO_DEBUG_PUSH_PROGRESS(message) \
  ::GameController::sharedController()->debugPushProgressMessage(message)
#define OO_DEBUG_POP_PROGRESS() \
  ::GameController::sharedController()->debugPopProgressMessage()
#else
#define OO_DEBUG_PROGRESS(message) \
  do {                             \
  } while (0)
#define OO_DEBUG_PUSH_PROGRESS(message) \
  do {                                  \
  } while (0)
#define OO_DEBUG_POP_PROGRESS() \
  do {                          \
  } while (0)
#endif
