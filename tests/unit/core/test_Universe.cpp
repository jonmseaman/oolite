/*	test_Universe.mm
        Unit tests for Universe (src/Core/Universe.h), the game's world.

        -initWithGameView: needs the whole game (a window, the resources, the
   player), so the test links the whole game but main
   (tests/unit/core/meson.build entry ['*']) and
   uses Universes that were never initialised, as the entity tests do: zeroed,
   as the runtime zeroed the ivars. The drawing is pinned by the integration tests, not
   here. The state a universe starts with, the settings
   and flags a headless universe can answer and their clamping, the post-FX and
        colour-blind modes, and the public members other classes read directly
   (the entity list, the collision lists, the cursor row, the ambient star
   light), which go through the small block of helpers below, the one place that
   knows where they live. The universe is one C++ object (new Universe(), never
   released) and the cases call its members; facadeAndPart pins the accessors
   over the members and a new universe's zeroes. Run: bash
   tests/run.sh unit
*/

#include <gtest/gtest.h>

#include "PlayerEntity.h"
#include "SpeechSynthesizer.h"
#include "Universe.h"
#include "oofnd/AutoreleaseScope.hpp"
#include "oofnd/Exception.hpp"  // -handleOoliteException:

extern PlayerEntity* gOOPlayer;  // the early cases run before the later ones
                                 // stand-in player is installed

#include "EntityManualRefs.h"  // the tests' manual entity references

// main.mm defines the debug flags, and the test has its own main.
#ifndef NDEBUG
uint32_t gDebugFlags = 0;
#endif

extern Universe* gSharedUniverse;
extern PlayerEntity* gOOPlayer;

namespace {

// A Universe that was never initialised, made UNIVERSE (-setAmbientLightLevel:
// asserts there is one).
Universe* NewUniverse() {
  Universe* universe = new Universe();  // never released
  gSharedUniverse = universe;
  return universe;
}

// The members other classes read directly.
unsigned EntityListCount(Universe* u) { return u->n_entities; }
Entity* SortedEntity(Universe* u, unsigned i) { return u->sortedEntities[i]; }
int CursorRow(Universe* u) { return u->cursor_row; }
GLfloat StarsAmbient(Universe* u, int i) { return u->stars_ambient[i]; }
bool ListHeadsEmpty(Universe* u) {
  return u->x_list_start == nullptr && u->y_list_start == nullptr &&
         u->z_list_start == nullptr;
}

}  // namespace

TEST(Universe, defaults) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    EXPECT_TRUE(u->sessionID() == 0);
    EXPECT_TRUE(!u->doingStartUp());
    EXPECT_TRUE(u->entityCount() == 0);
    EXPECT_TRUE(u->getTime() == 0.0 && u->getTimeDelta() == 0.0);
    EXPECT_TRUE(u->currentSystemID() == 0);
    EXPECT_TRUE(u->getViewDirection() == oo::ViewID::kForward);
    EXPECT_TRUE(u->getAmbientLightLevel() == 0.0f);
    EXPECT_TRUE(u->getAirResistanceFactor() == 0.0f);
    GLfloat* sky = u->getSkyClearColor();
    EXPECT_TRUE(sky[0] == 0.0f && sky[1] == 0.0f && sky[2] == 0.0f &&
             sky[3] == 0.0f);

    EXPECT_TRUE(u->getDetailLevel() == oo::GraphicsDetail::kMinimum);
    EXPECT_TRUE(u->reducedDetail() && !u->useShaders());
    EXPECT_TRUE(!u->bloom());
    EXPECT_TRUE(u->currentPostFX() == OO_POSTFX_NONE &&
             u->colorblindMode() == OO_POSTFX_NONE);

    EXPECT_TRUE(!u->getDisplayGUI() && !u->getDisplayFPS());
    EXPECT_TRUE(!u->getAutoSave() && !u->getAutoSaveNow() &&
             !u->getWireframeGraphics());
    EXPECT_TRUE(!u->getDoProcedurallyTexturedPlanets());
    EXPECT_TRUE(!u->getECMVisualFXEnabled());
    EXPECT_TRUE(u->getFramesDoneThisUpdate() == 0);
    EXPECT_TRUE(!u->pauseMessageVisible());
    EXPECT_TRUE(!u->permanentCommLog() && !u->permanentMessageLog() &&
             !u->autoMessageLogBg());
    EXPECT_TRUE(!u->witchspaceBreakPattern() &&
             !u->dockingClearanceProtocolActive());
    EXPECT_TRUE(u->breakPatternOver());
#ifndef NDEBUG
    EXPECT_TRUE(u->getTimeAccelerationFactor() ==
             0.0);  // the zeroed ivar; -initWithGameView: never set it
#else
    EXPECT_TRUE(u->getTimeAccelerationFactor() == 1.0);
#endif
  }
}

TEST(Universe, publicMembers) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    EXPECT_TRUE(EntityListCount(u) == 0);
    EXPECT_TRUE(SortedEntity(u, 0) == nullptr &&
             SortedEntity(u, UNIVERSE_MAX_ENTITIES) == nullptr);
    EXPECT_TRUE(ListHeadsEmpty(u));
    EXPECT_TRUE(CursorRow(u) == 0);
    EXPECT_TRUE(StarsAmbient(u, 0) == 0.0f && StarsAmbient(u, 3) == 0.0f);
  }
}

TEST(Universe, lightAndAir) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    u->setAmbientLightLevel(3.5f);
    EXPECT_TRUE(u->getAmbientLightLevel() == 3.5f);
    u->setAmbientLightLevel(12.0f);
    EXPECT_TRUE(u->getAmbientLightLevel() == 10.0f);  // clamped to 0 ... 10
    u->setAmbientLightLevel(-1.0f);
    EXPECT_TRUE(u->getAmbientLightLevel() == 0.0f);

    u->setAirResistanceFactor(0.25f);
    EXPECT_TRUE(u->getAirResistanceFactor() == 0.25f);
    u->setAirResistanceFactor(2.0f);
    EXPECT_TRUE(u->getAirResistanceFactor() == 1.0f);  // clamped to 0 ... 1
    u->setAirResistanceFactor(-1.0f);
    EXPECT_TRUE(u->getAirResistanceFactor() == 0.0f);

    // The sky colour's alpha is also the air resistance, clamped there but not
    // in the colour.
    u->setSkyColorRed(0.1f, 0.2f, 0.3f, 0.5f);
    GLfloat* sky = u->getSkyClearColor();
    EXPECT_TRUE(sky[0] == 0.1f && sky[1] == 0.2f && sky[2] == 0.3f &&
             sky[3] == 0.5f);
    EXPECT_TRUE(u->getAirResistanceFactor() == 0.5f);
    u->setSkyColorRed(0.0f, 0.0f, 0.0f, 3.0f);
    EXPECT_TRUE(sky[3] == 3.0f && u->getAirResistanceFactor() == 1.0f);
    EXPECT_TRUE(sky == u->getSkyClearColor());  // the live array
  }
}

TEST(Universe, postFX) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    u->setCurrentPostFX(OO_POSTFX_COLORBLINDNESS_DEUTER);
    EXPECT_TRUE(u->currentPostFX() == OO_POSTFX_COLORBLINDNESS_DEUTER &&
             u->colorblindMode() == OO_POSTFX_COLORBLINDNESS_DEUTER);

    // A non-colour-blind effect leaves the colour-blind mode, which ending the
    // effect restores.
    u->setCurrentPostFX(OO_POSTFX_CLOAK);
    EXPECT_TRUE(u->currentPostFX() == OO_POSTFX_CLOAK &&
             u->colorblindMode() == OO_POSTFX_COLORBLINDNESS_DEUTER);
    u->terminatePostFX(OO_POSTFX_GRAYSCALE);  // not the current one: nothing
    EXPECT_TRUE(u->currentPostFX() == OO_POSTFX_CLOAK);
    u->terminatePostFX(OO_POSTFX_CLOAK);
    EXPECT_TRUE(u->currentPostFX() == OO_POSTFX_COLORBLINDNESS_DEUTER);

    // Out of range (and 0) is none, which is also the colour-blind mode none.
    u->setCurrentPostFX(OO_POSTFX_ENDOFLIST);
    EXPECT_TRUE(u->currentPostFX() == OO_POSTFX_NONE &&
             u->colorblindMode() == OO_POSTFX_NONE);
    u->setCurrentPostFX(OO_POSTFX_CRT);
    u->setCurrentPostFX(-3);
    EXPECT_TRUE(u->currentPostFX() == OO_POSTFX_NONE &&
             u->colorblindMode() == OO_POSTFX_NONE);

    // The colour-blind modes cycle through none, protan, deuter, tritan.
    EXPECT_TRUE(u->nextColorblindMode(OO_POSTFX_NONE) ==
             OO_POSTFX_COLORBLINDNESS_PROTAN);
    EXPECT_TRUE(u->nextColorblindMode(OO_POSTFX_COLORBLINDNESS_TRITAN) ==
             OO_POSTFX_NONE);
    EXPECT_TRUE(u->prevColorblindMode(OO_POSTFX_NONE) ==
             OO_POSTFX_COLORBLINDNESS_TRITAN);
    EXPECT_TRUE(u->prevColorblindMode(OO_POSTFX_COLORBLINDNESS_DEUTER) ==
             OO_POSTFX_COLORBLINDNESS_PROTAN);

    // Bloom needs the extras detail level; a universe never initialised is at
    // the minimum.
    u->setBloom(true);
    EXPECT_TRUE(!u->bloom());
  }
}

TEST(Universe, flags) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    u->setDisplayFPS(7);
    EXPECT_TRUE(u->getDisplayFPS() == true);  // normalised
    u->setAutoSaveNow(true);
    EXPECT_TRUE(u->getAutoSaveNow());
    u->setPauseMessageVisible(true);
    EXPECT_TRUE(u->pauseMessageVisible());
    u->setPermanentMessageLog(true);
    u->setAutoMessageLogBg(2);
    u->setPermanentCommLog(true);
    EXPECT_TRUE(u->permanentMessageLog() && u->autoMessageLogBg() == true &&
             u->permanentCommLog());
    u->setWitchspaceBreakPattern(2);
    EXPECT_TRUE(u->witchspaceBreakPattern() == true);
    u->setECMVisualFXEnabled(true);
    EXPECT_TRUE(u->getECMVisualFXEnabled());
    u->resetFramesDoneThisUpdate();
    EXPECT_TRUE(u->getFramesDoneThisUpdate() == 0);

#ifndef NDEBUG
    u->setTimeAccelerationFactor(2.0);
    EXPECT_TRUE(u->getTimeAccelerationFactor() == 2.0);
    u->setTimeAccelerationFactor(TIME_ACCELERATION_FACTOR_MAX * 2);
    EXPECT_TRUE(u->getTimeAccelerationFactor() ==
             TIME_ACCELERATION_FACTOR_DEFAULT);
    u->setTimeAccelerationFactor(TIME_ACCELERATION_FACTOR_MIN / 2);
    EXPECT_TRUE(u->getTimeAccelerationFactor() ==
             TIME_ACCELERATION_FACTOR_DEFAULT);
#endif

    // Each universe has its own state.
    Universe* other = NewUniverse();
    EXPECT_TRUE(!other->getDisplayFPS() && !other->pauseMessageVisible() &&
             u->getDisplayFPS());
  }
}

// The universe is one C++ object, whose accessors answer its members and which
// starts zeroed.
TEST(Universe, facadeAndPart) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    // The accessors answer the part's members, and the setters set them.
    u->setAmbientLightLevel(2.5f);
    EXPECT_TRUE(part->ambientLightLevel == 2.5f);
    part->universal_time = 42.0;
    part->_sessionID = 3;
    EXPECT_TRUE(u->getTime() == 42.0 && u->sessionID() == 3);
    u->setCurrentPostFX(OO_POSTFX_COLORBLINDNESS_TRITAN);
    EXPECT_TRUE(part->_currentPostFX == OO_POSTFX_COLORBLINDNESS_TRITAN &&
             part->_colorblindMode == OO_POSTFX_COLORBLINDNESS_TRITAN);

    // A new universe is zeroed, as the runtime zeroed the ivars.
    Universe* fresh =
        new Universe();  // never released: its teardown clears UNIVERSE
    EXPECT_TRUE(fresh->n_entities == 0 && fresh->x_list_start == nullptr &&
             fresh->gameView == nullptr);
    EXPECT_TRUE(fresh->sortedEntities[UNIVERSE_MAX_ENTITIES] == nullptr &&
             fresh->frustum[5][3] == 0.0f);
    EXPECT_TRUE(fresh->entities.empty() && fresh->demo_ships.isNull() &&
             !fresh->currentMessage.has_value());
    EXPECT_TRUE(gSharedUniverse == u);
  }
}

// The units a universe that was never initialised can answer,
// Pausing, quitting and the set-up from a station or witchspace need
// the player, the GUI and the game controller, and is pinned by the integration tests.

TEST(Universe, slice2StartUpFlagsAddOnsAndEntityList) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    part->_doingStartUp = true;
    part->_sessionID = 7;
    EXPECT_TRUE(u->doingStartUp() && u->sessionID() == 7);

    // The add-ons in use: a universe never initialised has the empty string,
    // not none.
    std::optional<std::string> addOns = u->getUseAddOns();
    EXPECT_TRUE(addOns.has_value() && addOns->empty());
    part->useAddOns = "strict";
    EXPECT_TRUE(u->getUseAddOns() == std::optional<std::string>("strict"));
    // The same add-ons without forcing: nothing to reinitialise, YES.
    EXPECT_TRUE(u->setUseAddOns("strict", true));
    EXPECT_TRUE(u->setUseAddOns("strict", false, false));
    EXPECT_TRUE(part->useAddOns == "strict");

    EXPECT_TRUE(u->entityCount() == 0 && u->entityList().empty());

    // The colour-blind modes step through the four in both directions, and
    // wrap.
    int mode = OO_POSTFX_NONE;
    for (int i = 0; i < 4; i++) mode = u->nextColorblindMode(mode);
    EXPECT_TRUE(mode == OO_POSTFX_NONE);
    for (int i = 0; i < 4; i++) mode = u->prevColorblindMode(mode);
    EXPECT_TRUE(mode == OO_POSTFX_NONE);
    EXPECT_TRUE(u->nextColorblindMode(OO_POSTFX_COLORBLINDNESS_PROTAN) ==
             OO_POSTFX_COLORBLINDNESS_DEUTER);

    // Bloom is the flag at the extras detail level only.
    u->setBloom(true);
    EXPECT_TRUE(part->_bloom == true && !u->bloom());
  }
}

TEST(Universe, slice4PopulatorSettings) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    EXPECT_TRUE(u->getPopulatorSettings().isNull());  // none until cleared or set
    EXPECT_TRUE(!u->deterministicPopulation());
    part->deterministic_population = true;
    EXPECT_TRUE(u->deterministicPopulation());

    u->setPopulatorSetting("pirates", oo::PList(std::string("some")));
    oo::PList settings = u->getPopulatorSettings();
    EXPECT_TRUE(settings.isDict() &&
             settings.getIf<oo::PList::Dict>()->size() == 1);
    EXPECT_TRUE(settings.find("pirates") != nullptr &&
             settings.get<std::string>("pirates") == "some");

    // A null setting removes the key.
    u->setPopulatorSetting("traders", oo::PList(std::string("more")));
    u->setPopulatorSetting("pirates", oo::PList());
    settings = u->getPopulatorSettings();
    EXPECT_TRUE(settings.getIf<oo::PList::Dict>()->size() == 1 &&
             settings.find("pirates") == nullptr &&
             settings.find("traders") != nullptr);

    u->clearSystemPopulator();
    settings = u->getPopulatorSettings();
    EXPECT_TRUE(settings.isDict() && settings.getIf<oo::PList::Dict>()->empty());
  }
}

TEST(Universe, slice5MainLightPosition) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    u->setMainLightPosition(make_vector(1.0f, -2.0f, 3.5f));
    EXPECT_TRUE(part->main_light_position[0] == 1.0f &&
             part->main_light_position[1] == -2.0f);
    EXPECT_TRUE(part->main_light_position[2] == 3.5f &&
             part->main_light_position[3] == 1.0f);

    u->setAmbientLightLevel(4.0f);
    EXPECT_TRUE(u->getAmbientLightLevel() == 4.0f &&
             part->ambientLightLevel == 4.0f);
  }
}

TEST(Universe, slice6CoordinateSystemStrings) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    // Anything but four tokens is the origin, not an error.
    HPVector v = u->coordinatesFromCoordinateSystemString("wpu 1 2");
    EXPECT_TRUE(v.x == 0.0 && v.y == 0.0 && v.z == 0.0);
    v = u->coordinatesFromCoordinateSystemString("");
    EXPECT_TRUE(v.x == 0.0 && v.y == 0.0 && v.z == 0.0);
    v = u->coordinatesFromCoordinateSystemString("wpu 1 2 3 4");
    EXPECT_TRUE(v.x == 0.0 && v.y == 0.0 && v.z == 0.0);
  }
}

TEST(Universe, slice7RoleCategoriesAndFlags) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    EXPECT_TRUE(!u->roleIsPirateVictim("trader"));  // no categories loaded
    part->roleCategories = oo::PList(oo::PList::Dict{
        {"oolite-pirate-victim",
         oo::PList(oo::PList::Array{oo::PList(std::string("trader")),
                                    oo::PList(std::string("courier"))})},
        {"oolite-hunters",
         oo::PList(oo::PList::Array{oo::PList(std::string("hunter"))})},
    });
    EXPECT_TRUE(u->roleIsPirateVictim("trader") &&
             u->roleIsPirateVictim("courier"));
    EXPECT_TRUE(!u->roleIsPirateVictim("hunter") && !u->roleIsPirateVictim(""));
    EXPECT_TRUE(u->role("hunter", "oolite-hunters"));
    EXPECT_TRUE(!u->role("hunter", "oolite-nothing"));

    // No witchpoint buoy among no entities: the minimum.
    EXPECT_TRUE(u->safeWitchspaceExitDistance() == MIN_DISTANCE_TO_BUOY);

    part->_dockingClearanceProtocolActive = true;
    EXPECT_TRUE(u->dockingClearanceProtocolActive());
    u->setWitchspaceBreakPattern(false);
    EXPECT_TRUE(!u->witchspaceBreakPattern());
  }
}

TEST(Universe, slice8StationsAndPlanets) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    // No sun: no main station is looked for; no planets, no stations.
    EXPECT_TRUE(u->station() == nullptr && u->planet() == nullptr);
    EXPECT_TRUE(u->planets().empty() && u->stations().empty());
    EXPECT_TRUE(u->stationWithRole("", make_HPvector(0, 0, 0)) == nullptr);
    EXPECT_TRUE(u->stationWithRole("coriolis", make_HPvector(0, 0, 0)) == nullptr);
  }
}

TEST(Universe, slice9BeaconsWaypointsBreakPatternAndAIs) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    EXPECT_TRUE(u->firstBeacon() == nullptr && u->lastBeacon() == nullptr);
    u->resetBeacons();
    EXPECT_TRUE(u->firstBeacon() == nullptr && u->lastBeacon() == nullptr);
    EXPECT_TRUE(u->wormholes().empty() && u->currentWaypoints().empty());

    part->breakPatternCounter = 3;
    EXPECT_TRUE(!u->breakPatternOver());
#if !OO_DEBUG  // the debug build asserts that PLAYER is set (OOGetPlayer()), so
               // only a release-style build can ask with none
    PlayerEntity* standIn = gOOPlayer;
    gOOPlayer = nullptr;  // no player: an earlier case leaves its stand-in
                          // (SetUpTestPlayer())
    EXPECT_TRUE(u->breakPatternHide());  // no player
    gOOPlayer = standIn;
#endif
    part->breakPatternCounter = 0;
    EXPECT_TRUE(u->breakPatternOver());

    EXPECT_TRUE(!u->defaultAIForRole("pirate").has_value());
    part->autoAIMap = oo::PList(
        oo::PList::Dict{{"pirate", oo::PList(std::string("pirateAI.plist"))}});
    EXPECT_TRUE(u->defaultAIForRole("pirate") ==
             std::optional<std::string>("pirateAI.plist"));
    EXPECT_TRUE(!u->defaultAIForRole("trader").has_value());

    u->setSkyColorRed(0.5f, 0.25f, 0.125f, 0.75f);
    EXPECT_TRUE(part->skyClearColor[0] == 0.5f &&
             part->skyClearColor[3] == 0.75f &&
             u->getAirResistanceFactor() == 0.75f);
  }
}

TEST(Universe, slice10GameViewAndCommodities) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    EXPECT_TRUE(u->getGameView() == nullptr && u->gameController() == nullptr);
    u->setGameView(nullptr);
    EXPECT_TRUE(u->getGameView() == nullptr);
    EXPECT_TRUE(u->getCommodities() == nullptr);
  }
}

TEST(Universe, slice11ViewFrustum) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    // A zeroed frustum: every plane's distance is 0, which a sphere of radius r
    // > 0 is not behind.
    EXPECT_TRUE(
        u->viewFrustumIntersectsSphereAt(make_vector(1.0f, 2.0f, 3.0f), 1.0f));
    EXPECT_TRUE(
        !u->viewFrustumIntersectsSphereAt(make_vector(1.0f, 2.0f, 3.0f), 0.0f));

    // One plane, x >= 0 (the others pass everything): a sphere is outside only
    // when wholly behind it.
    for (int p = 0; p < 6; p++) {
      part->frustum[p][0] = part->frustum[p][1] = part->frustum[p][2] = 0.0f;
      part->frustum[p][3] = 1000.0f;
    }
    part->frustum[2][0] = 1.0f;
    part->frustum[2][3] = 0.0f;
    EXPECT_TRUE(
        u->viewFrustumIntersectsSphereAt(make_vector(5.0f, 0.0f, 0.0f), 1.0f));
    EXPECT_TRUE(
        u->viewFrustumIntersectsSphereAt(make_vector(-0.5f, 0.0f, 0.0f), 1.0f));
    EXPECT_TRUE(!u->viewFrustumIntersectsSphereAt(make_vector(-5.0f, 0.0f, 0.0f),
                                               1.0f));
  }
}

TEST(Universe, slice12FrameCounterAndViewMatrix) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Universe* part = u;

    part->framesDoneThisUpdate = 4;
    EXPECT_TRUE(u->getFramesDoneThisUpdate() == 4);
    u->resetFramesDoneThisUpdate();
    EXPECT_TRUE(u->getFramesDoneThisUpdate() == 0 &&
             part->framesDoneThisUpdate == 0);

    part->viewMatrix = kIdentityMatrix;
    EXPECT_TRUE(oo::MatrixEqual(u->getViewMatrix(), kIdentityMatrix));
  }
}

namespace {
void SetUpTestPlayer();
}  // namespace

TEST(Universe, slice13EntityLookUp) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    SetUpTestPlayer();  // PLAYER, which the debug build asserts is set; id 100
                        // answers it

    // No target, an empty slot and out of range are nil; 100 is the player's.
    EXPECT_TRUE(u->entityForUniversalID(NO_TARGET) == nullptr);
    EXPECT_TRUE(u->entityForUniversalID(MIN_ENTITY_UID + 1) == nullptr);
    EXPECT_TRUE(u->entityForUniversalID(MAX_ENTITY_UID + 1) == nullptr);
    EXPECT_TRUE(u->entityForUniversalID(100) == PLAYER);

    // No demo ships among no entities: the demo ship is cleared.
    u->removeDemoShips();
    EXPECT_TRUE(u->demo_ship == nullptr && u->entityCount() == 0);
  }
}

// Demo ships, safe vectors, hazards on route, laser
// hits. The entities sit in the universe's sorted list by hand (no
// -addEntity:, which needs the whole game).

// PLAYER: a stand-in (OOGetPlayer() asserts there is a player, and an entity's
// position is kept relative to the player's viewpoint, as test_Entity's
// TestPlayer). It answers the player messages the tests reach as an absent
// player's nil did.
class UniverseTestPlayer : public PlayerEntity {
 public:
  HPVector viewpointPosition() override { return kZeroHPVector; }
  ::StationEntity* dockedStation() override { return nullptr; }
};

// A C++ player, as PlayerEntity::sharedPlayer() makes
// the game's, retained (+1).
template <class T>
T* NewTestPlayer() {
  std::shared_ptr<T> player = oo::makeShared<T>();
  {
    oo::AutoreleaseScope scope;
    oo::RetainEntity(oo::MadeEntity(player));
  }
  return player.get();
}

namespace {

void SetUpTestPlayer() {
  static UniverseTestPlayer* player = nullptr;
  if (player == nullptr)
    player = NewTestPlayer<UniverseTestPlayer>();  // never released, as the
                                                   // player is not
  gOOPlayer = player;
}

void SetSortedEntities(Universe* u, std::initializer_list<Entity*> list) {
  unsigned n = 0;
  for (Entity* e : list) u->sortedEntities[n++] = e;
  u->sortedEntities[n] = nullptr;
  u->n_entities = n;
}

Entity* MakeEntity(HPVector position, GLfloat radius) {
  SetUpTestPlayer();
  Entity* entity = oo::MadeEntity(oo::makeShared<Entity>());
  entity->setPosition(position);
  entity->setCollisionRadius(radius);
  return entity;
}

}  // namespace

class Slice14GhostEntity : public Entity  // an entity nothing collides with
{
 public:
  bool canCollide() override { return false; }
};

TEST(Universe, slice14NoEntity) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    HPVector p2 = make_HPvector(0, 0, 1000);

    EXPECT_TRUE(!u->isVectorClearFromEntity(nullptr, 0, p2));
    EXPECT_TRUE(u->hazardOnRouteFromEntity(nullptr, 0, p2) == nullptr);
    EXPECT_TRUE(HPvector_equal(u->getSafeVectorFromEntity(nullptr, 0, p2),
                            kZeroHPVector));
    EXPECT_TRUE(u->firstShipHitByLaserFromShip(nullptr, oo::WeaponFacing::kForward,
                                            kZeroVector, NULL) == nullptr);
    // The demo ship needs a docked player; with none there is no ship.
    SetUpTestPlayer();
    EXPECT_TRUE(u->makeDemoShipWithRole("oolite-test", true) == nullptr);
  }
}

TEST(Universe, slice14ClearRoute) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Entity* e1 = MakeEntity(make_HPvector(0, 0, 0), 10);
    HPVector p2 = make_HPvector(0, 0, 1000);

    // Nothing else in the universe: clear, no hazard, the destination is safe
    // as it is.
    SetSortedEntities(u, {e1});
    EXPECT_TRUE(u->isVectorClearFromEntity(e1, 0, p2));
    EXPECT_TRUE(u->hazardOnRouteFromEntity(e1, 0, p2) == nullptr);
    EXPECT_TRUE(HPvector_equal(u->getSafeVectorFromEntity(e1, 0, p2), p2));

    // An entity off the route, behind the start, or beyond the destination is
    // no hazard.
    Entity* aside = MakeEntity(make_HPvector(500, 0, 500), 50);
    Entity* behind = MakeEntity(make_HPvector(0, 0, -300), 50);
    Entity* beyond = MakeEntity(make_HPvector(0, 0, 1500), 50);
    SetSortedEntities(u, {e1, aside, behind, beyond});
    EXPECT_TRUE(u->isVectorClearFromEntity(e1, 0, p2));
    EXPECT_TRUE(u->hazardOnRouteFromEntity(e1, 0, p2) == nullptr);
    EXPECT_TRUE(HPvector_equal(u->getSafeVectorFromEntity(e1, 0, p2), p2));

    // An entity nothing collides with is no hazard either.
    Entity* ghost = oo::MadeEntity(oo::makeShared<Slice14GhostEntity>());
    ghost->setPosition(make_HPvector(0, 0, 500));
    ghost->setCollisionRadius(50);
    SetSortedEntities(u, {e1, ghost});
    EXPECT_TRUE(u->isVectorClearFromEntity(e1, 0, p2));
    EXPECT_TRUE(u->hazardOnRouteFromEntity(e1, 0, p2) == nullptr);
    u->n_entities = 0;
  }
}

TEST(Universe, slice14Hazard) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Entity* e1 = MakeEntity(make_HPvector(0, 0, 0), 10);
    Entity* rock = MakeEntity(make_HPvector(20, 0, 500), 50);
    HPVector p2 = make_HPvector(0, 0, 1000);
    SetSortedEntities(u, {e1, rock});

    EXPECT_TRUE(!u->isVectorClearFromEntity(e1, 0, p2));
    EXPECT_TRUE(u->hazardOnRouteFromEntity(e1, 0, p2) == rock);

    // The safe vector steers short of the rock and away from the side it is on.
    HPVector safe = u->getSafeVectorFromEntity(e1, 0, p2);
    EXPECT_TRUE(!HPvector_equal(safe, p2));
    EXPECT_TRUE(safe.z < 500 && safe.x < 20);

    // Within range of the destination already: clear, whatever is in the way.
    EXPECT_TRUE(u->isVectorClearFromEntity(e1, 2000, p2));
    EXPECT_TRUE(u->hazardOnRouteFromEntity(e1, 2000, p2) == nullptr);

    // Stopping short of the rock: the route is clear.
    EXPECT_TRUE(u->isVectorClearFromEntity(e1, 600, p2));
    EXPECT_TRUE(u->hazardOnRouteFromEntity(e1, 600, p2) == nullptr);
    u->n_entities = 0;
  }
}

// Counting and finding entities by predicate, time,
// collisions, the view direction. The entities sit in the sorted list by hand,
// as the demo-ship cases do. Counts as a ship for the ship predicates (a C++
// entity whose ship flag, which -isShip and the predicates read, is set).
class Slice15ShipLike : public Entity {
 public:
  Slice15ShipLike() { isShip = true; }
};

namespace {

Entity* MakeShipLike(HPVector position, GLfloat radius) {
  Entity* entity = oo::MadeEntity(oo::makeShared<Slice15ShipLike>());
  entity->setPosition(position);
  entity->setCollisionRadius(radius);
  return entity;
}

bool IsFarPredicate(Entity* entity,
                    void* parameter)  // x beyond *(double *)parameter
{
  return entity->getPosition().x > *(double*)parameter;
}

}  // namespace

TEST(Universe, slice15CountAndFind) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Entity* a = MakeEntity(make_HPvector(0, 0, 0), 10);
    Entity* b = MakeEntity(make_HPvector(100, 0, 0), 10);
    Entity* c = MakeShipLike(make_HPvector(1000, 0, 0), 10);
    SetSortedEntities(u, {a, b, c});

    // No predicate is every entity; no entity counts from the origin; the
    // reference itself never counts.
    EXPECT_TRUE(u->countEntitiesMatchingPredicate(NULL, NULL, -1, nullptr) == 3);
    EXPECT_TRUE(u->countEntitiesMatchingPredicate(NULL, NULL, -1, a) == 2);
    // The range reaches the other entity's surface: b's is 90 away from a, c's
    // 990.
    EXPECT_TRUE(u->countEntitiesMatchingPredicate(NULL, NULL, 95, a) == 1);
    EXPECT_TRUE(u->countEntitiesMatchingPredicate(NULL, NULL, 85, a) == 0);
    double limit = 50;
    EXPECT_TRUE(u->countEntitiesMatchingPredicate(IsFarPredicate, &limit, -1,
                                               nullptr) == 2);

    // Ships: only c.
    EXPECT_TRUE(u->countShipsMatchingPredicate(NULL, NULL, -1, a) == 1);
    EXPECT_TRUE(u->countShipsMatchingPredicate(IsFarPredicate, &limit, -1,
                                            nullptr) == 1);
    EXPECT_TRUE(u->countShipsMatchingPredicate(NULL, NULL, 500, a) == 0);

    std::vector<oo::EntityHold> found =
        u->findEntitiesMatchingPredicate(NULL, NULL, -1, a);
    EXPECT_TRUE(found.size() == 2 && found[0].get() == b &&
             found[1].get() == c);  // in the sorted list's order
    found = u->findEntitiesMatchingPredicate(IsFarPredicate, &limit, 95, a);
    EXPECT_TRUE(found.size() == 1 && found[0].get() == b);
    found = u->findShipsMatchingPredicate(NULL, NULL, -1, nullptr);
    EXPECT_TRUE(found.size() == 1 && found[0].get() == c);
    EXPECT_TRUE(
        u->findVisualEffectsMatchingPredicate(NULL, NULL, -1, nullptr).empty());

    // Within range of an entity: the ships only; none for no entity.
    EXPECT_TRUE(u->entitiesWithinRange(2000, a).size() == 1);
    EXPECT_TRUE(u->entitiesWithinRange(500, a).empty());
    EXPECT_TRUE(u->entitiesWithinRange(2000, nullptr).empty());

    // The scan class.
    c->setScanClass(oo::ScanClass::kRock);
    EXPECT_TRUE(u->countShipsWithScanClass(oo::ScanClass::kRock, -1, nullptr) == 1);
    EXPECT_TRUE(u->countShipsWithScanClass(oo::ScanClass::kNeutral, -1, nullptr) == 0);

    u->n_entities = 0;
  }
}

TEST(Universe, slice15FindOneAndNearest) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Entity* a = MakeEntity(make_HPvector(0, 0, 0), 10);
    Entity* b = MakeEntity(make_HPvector(300, 0, 0), 10);
    Entity* c = MakeShipLike(make_HPvector(200, 0, 0), 10);
    Entity* d = MakeShipLike(make_HPvector(-500, 0, 0), 10);
    SetSortedEntities(u, {a, b, c, d});
    double limit = 250;

    EXPECT_TRUE(u->findOneEntityMatchingPredicate(NULL, NULL) == a);
    EXPECT_TRUE(u->findOneEntityMatchingPredicate(IsFarPredicate, &limit) == b);
    limit = 5000;
    EXPECT_TRUE(u->findOneEntityMatchingPredicate(IsFarPredicate, &limit) == nullptr);

    EXPECT_TRUE(u->nearestEntityMatchingPredicate(NULL, NULL, a) == c);
    EXPECT_TRUE(u->nearestEntityMatchingPredicate(NULL, NULL, nullptr) == a);
    limit = 250;
    EXPECT_TRUE(u->nearestEntityMatchingPredicate(IsFarPredicate, &limit, a) == b);
    EXPECT_TRUE(u->nearestShipMatchingPredicate(NULL, NULL, b) == c);
    EXPECT_TRUE(u->nearestShipMatchingPredicate(IsFarPredicate, &limit, a) == nullptr);
    limit = -1000;
    EXPECT_TRUE(u->nearestShipMatchingPredicate(IsFarPredicate, &limit, c) == d);

    u->n_entities = 0;
  }
}

TEST(Universe, slice15TimeAndCollisions) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->universal_time = 12.5;
    u->time_delta = 0.25;
    EXPECT_TRUE(u->getTime() == 12.5 && u->getTimeDelta() == 0.25);

    // No collision region yet: the description is a dash.
    EXPECT_TRUE(u->collisionDescription() == "-");
    u->dumpCollisions();
    EXPECT_TRUE(u->dumpCollisionInfo);

    u->viewDirection = oo::ViewID::kAft;
    EXPECT_TRUE(u->getViewDirection() == oo::ViewID::kAft);
  }
}

// The view direction, custom sounds, screen
// backgrounds, messages. A headless universe has no GUIs and no player (the
// messages that reach the player's script events are left to the integration tests), so
// the messages are seen in the members that remember them (the current message
// and its repeat times).
namespace {

std::optional<std::string> CurrentMessage(Universe* u) {
  return u->currentMessage;
}
oo::TimeAbsolute MessageRepeatTime(Universe* u) { return u->messageRepeatTime; }
oo::TimeAbsolute CountdownRepeatTime(Universe* u) {
  return u->countdown_messageRepeatTime;
}

}  // namespace

TEST(Universe, slice16Messages) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->universal_time = 10.0;

    u->displayMessage(std::string("a"), 3);
    EXPECT_TRUE(CurrentMessage(u) == "a" && MessageRepeatTime(u) == 16.0);
    u->universal_time = 12.0;
    u->displayMessage(std::string("a"),
                      3);  // the same message, too soon: nothing
    EXPECT_TRUE(MessageRepeatTime(u) == 16.0);
    u->displayMessage(std::string("b"), 3);
    EXPECT_TRUE(CurrentMessage(u) == "b" && MessageRepeatTime(u) == 18.0);
    u->universal_time = 20.0;
    u->displayMessage(std::string("b"),
                      3);  // the same, once the repeat time has passed
    EXPECT_TRUE(CurrentMessage(u) == "b" && MessageRepeatTime(u) == 26.0);

    // A countdown message waits for its own repeat time, whatever the message.
    u->displayCountdownMessage(std::string("c"), 5);
    EXPECT_TRUE(CurrentMessage(u) == "c" && CountdownRepeatTime(u) == 25.0);
    u->displayCountdownMessage(std::string("d"), 5);
    EXPECT_TRUE(CurrentMessage(u) == "c" && CountdownRepeatTime(u) == 25.0);
    u->displayCountdownMessage(std::string("c"),
                               5);  // the same message: nothing
    EXPECT_TRUE(CountdownRepeatTime(u) == 25.0);

    u->clearPreviousMessage();
    EXPECT_TRUE(!CurrentMessage(u).has_value());
  }
}

TEST(Universe, slice16ViewDirection) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    // The view it already has, with no GUI shown: nothing changes and nothing
    // is said. (A change speaks through the player's script events, which need
    // the whole game.)
    u->viewDirection = oo::ViewID::kAft;
    u->setViewDirection(oo::ViewID::kAft);
    EXPECT_TRUE(u->getViewDirection() == oo::ViewID::kAft &&
             !CurrentMessage(u).has_value() && !u->getDisplayGUI());
  }
}

TEST(Universe, slice16SoundsAndBackgrounds) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->customSounds = oo::PList(oo::PList::Dict{
        {"[slice16-boom]", oo::PList("boom.ogg")},
        {"[slice16-alias]", oo::PList("[slice16-boom]")},
        {"[slice16-loop1]", oo::PList("[slice16-loop2]")},
        {"[slice16-loop2]", oo::PList("[slice16-loop1]")},
    });

    EXPECT_TRUE(u->soundNameForCustomSoundKey("[slice16-boom]") == "boom.ogg");
    EXPECT_TRUE(u->soundNameForCustomSoundKey("[slice16-alias]") == "boom.ogg");
    EXPECT_TRUE(!u->soundNameForCustomSoundKey("[slice16-missing]").has_value());
    EXPECT_TRUE(!u->soundNameForCustomSoundKey("[slice16-loop1]")
                  .has_value());  // recursion: no sound

    // Backgrounds: none loaded, setting changes nothing; loaded, set and remove
    // by key.
    u->setScreenTextureDescriptorForKey("slice16", oo::PList("x.png"));
    EXPECT_TRUE(u->screenBackgrounds.isNull());
    u->screenBackgrounds = oo::PList(oo::PList::Dict{});
    u->setScreenTextureDescriptorForKey("slice16", oo::PList("x.png"));
    const oo::PList* set = u->screenBackgrounds.find("slice16");
    EXPECT_TRUE(set != nullptr && set->isString());
    u->setScreenTextureDescriptorForKey("slice16", oo::PList());
    EXPECT_TRUE(u->screenBackgrounds.find("slice16") == nullptr);
    // With no GUI to preload it, no descriptor is answered.
    u->setScreenTextureDescriptorForKey("slice16", oo::PList("x.png"));
    EXPECT_TRUE(u->screenTextureDescriptorForKey("slice16").isNull());
  }
}

// Update:, time acceleration, ECM visual effects.
// A
// full update needs the whole game (the player, the JavaScript engine); a
// universe whose updates are off only lets go of the dead.
TEST(Universe, slice17UpdateOff) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    SetUpTestPlayer();  // a player that is not dead: no dead player's update
    u->no_update = true;
    u->universal_time = 5.0;
    u->time_delta = 0.5;
    Entity* dead = nullptr;
    {
      oo::AutoreleaseScope scope;  // the making's autoreleases drain here
      dead = oo::RetainEntity(oo::MadeEntity(oo::makeShared<Entity>()));
      u->entitiesDeadThisUpdate.emplace_back(oo::Hold(dead));
    }
    oo::ReleaseEntity(dead);

    {
      oo::AutoreleaseScope scope;
      u->update(1.0);
      EXPECT_TRUE(u->getTime() == 5.0 &&
               u->getTimeDelta() == 0.5);  // no time passes
      EXPECT_TRUE(u->entitiesDeadThisUpdate.empty());
      EXPECT_TRUE(dead->weak_from_this().use_count() == 1);  // alive until the pool drains
    }
  }
}

TEST(Universe, slice17Settings) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    u->setECMVisualFXEnabled(true);
    EXPECT_TRUE(u->getECMVisualFXEnabled() && u->ECMVisualFXEnabled);
    u->setECMVisualFXEnabled(false);
    EXPECT_TRUE(!u->getECMVisualFXEnabled());

    u->setTimeAccelerationFactor(4.0);
#ifndef NDEBUG
    EXPECT_TRUE(u->getTimeAccelerationFactor() == 4.0);
    u->setTimeAccelerationFactor(100.0);
    EXPECT_TRUE(u->getTimeAccelerationFactor() ==
             TIME_ACCELERATION_FACTOR_DEFAULT);
#else
    EXPECT_TRUE(u->getTimeAccelerationFactor() == 1.0);
#endif
  }
}

// FilterSortedLists, which marks the entities that
// cannot meet another on the z axis and chains the rest for the collision test.
// The x, y and z lists are linked by hand in one order.
namespace {

void LinkLists(Universe* u, std::initializer_list<Entity*> list) {
  Entity* previous = nullptr;
  for (Entity* e : list) {
    Entity* part = e;
    part->x_previous = part->y_previous = part->z_previous = previous;
    part->x_next = part->y_next = part->z_next = nullptr;
    if (previous != nullptr)
      previous->x_next = previous->y_next = previous->z_next = part;
    previous = e;
  }
  Entity* first = list.size() > 0 ? *list.begin() : nullptr;
  u->x_list_start = u->y_list_start = u->z_list_start = first;
}

}  // namespace

TEST(Universe, slice18FilterSortedLists) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Entity* a = MakeEntity(make_HPvector(0, 0, 0), 10);
    Entity* ghost = oo::MadeEntity(oo::makeShared<Slice14GhostEntity>());
    ghost->setPosition(make_HPvector(0, 0, 5));
    ghost->setCollisionRadius(10);
    Entity* b = MakeEntity(make_HPvector(0, 0, 15), 10);
    Entity* c = MakeEntity(make_HPvector(0, 0, 1000), 10);
    a->collision_chain = c;  // stale chains are cleared
    c->collision_chain = a;
    LinkLists(u, {a, ghost, b, c});

    u->filterSortedLists();

    // a and b overlap on z: chained, past the entity that cannot collide; c is
    // alone.
    EXPECT_TRUE(a->collision_chain == b);
    EXPECT_TRUE(b->collision_chain == nullptr);
    EXPECT_TRUE(c->collision_chain == nullptr && ghost->collision_chain == nullptr);
    EXPECT_TRUE(a->collisionTestFilter == 0 && b->collisionTestFilter == 0);
    EXPECT_TRUE(c->collisionTestFilter == 1);
    EXPECT_TRUE(ghost->collisionTestFilter == 3);

    LinkLists(u, {});
    u->filterSortedLists();  // no entities: nothing to do
    EXPECT_TRUE(u->z_list_start == nullptr);
  }
}

// Galaxy and system changes, descriptions, scenarios,
// characters, mission text, system data and names, finding systems. A
// headless universe has no system manager, so the state these answer is set in
// the members by hand.
TEST(Universe, slice19Descriptions) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->_descriptions = oo::PList(oo::PList::Dict{
        {"slice19-text", oo::PList("Hello")},
        {"slice19-array",
         oo::PList(oo::PList::Array{oo::PList("zero"), oo::PList("one")})},
        {"slice19-flag", oo::PList(true)},
    });
    u->_descriptionsGeneration = 7;

    const oo::PList* descriptions = u->descriptions();
    EXPECT_TRUE(descriptions == &u->_descriptions);
    EXPECT_TRUE(u->descriptionsGeneration() == 7);
    EXPECT_TRUE(u->descriptionForKey("slice19-text") == "Hello");
    EXPECT_TRUE(!u->descriptionForKey("slice19-missing").has_value());
    EXPECT_TRUE(u->descriptionForArrayKey("slice19-array", 1) == "one");
    EXPECT_TRUE(!u->descriptionForArrayKey("slice19-array", 2).has_value());
    EXPECT_TRUE(!u->descriptionForArrayKey("slice19-text", 0).has_value());
    EXPECT_TRUE(u->descriptionBooleanForKey("slice19-flag"));
    EXPECT_TRUE(!u->descriptionBooleanForKey("slice19-missing"));
    EXPECT_TRUE(oo::LookUpDescriptionPRIV("slice19-text") == "Hello");
  }
}

TEST(Universe, slice19DataAndNames) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->explosionSettings = oo::PList(oo::PList::Dict{
        {"slice19-boom",
         oo::PList(oo::PList::Dict{{"size", oo::PList(2.0)}})}});
    u->_scenarios = oo::PList(oo::PList::Array{oo::PList("s")});
    u->characters = oo::PList(oo::PList::Dict{{"c", oo::PList("x")}});
    u->missiontext = oo::PList(oo::PList::Dict{{"m", oo::PList("y")}});
    u->systemID = 42;

    EXPECT_TRUE(u->explosionSetting("slice19-boom").get<double>("size") == 2.0);
    EXPECT_TRUE(u->explosionSetting("slice19-missing").isNull());
    EXPECT_TRUE(u->scenarios().count() == 1);
    EXPECT_TRUE(u->getCharacters().get<std::string>("c") == "x");
    EXPECT_TRUE(u->getMissiontext().get<std::string>("m") == "y");
    EXPECT_TRUE(u->currentSystemID() == 42);
    EXPECT_TRUE(u->getSystemManager() == nullptr);

    EXPECT_TRUE(u->keyForPlanetOverridesForSystem(7, 2) == "2 7");
    EXPECT_TRUE(u->keyForInterstellarOverridesForSystems(3, 4, 2) ==
             "interstellar: 2 3 4");

    // Names are found whatever their case; a missing name matches nothing.
    u->system_names[5] = std::string("Lave");
    u->system_names[9] = std::string("Diso");
    EXPECT_TRUE(u->findSystemFromName("lave") == 5);
    EXPECT_TRUE(u->findSystemFromName("DISO") == 9);
    EXPECT_TRUE(u->findSystemFromName("Zaonce") == -1);

    // No sun in the universe: interstellar space.
    EXPECT_TRUE(u->inInterstellarSpace());
  }
}

// Neighbouring systems, system-name look-up, routes,
// planet textures, global and equipment data, the commodity market, time
// descriptions. With no system manager, what needs the galaxy's data is left to
// the integration tests.
TEST(Universe, slice20NamesAndRoutes) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->system_names[5] = std::string("Lave");
    EXPECT_TRUE(u->systemNameIndex(5) == "Lave");
    EXPECT_TRUE(u->systemNameIndex(256 + 5) == "Lave");  // the index wraps at 256
    EXPECT_TRUE(!u->systemNameIndex(6).has_value());
    EXPECT_TRUE(u->systemsFound() == (bool*)u->system_found);

    // No route from or to interstellar space, or outside the galaxy.
    EXPECT_TRUE(u->routeFromSystem(-1, 7, oo::RouteType::kJumps).isNull());
    EXPECT_TRUE(u->routeFromSystem(7, -1, oo::RouteType::kTime).isNull());
    EXPECT_TRUE(u->routeFromSystem(300, 7, oo::RouteType::kJumps).isNull());

    // The current system's neighbours, once cached, are the cache.
    u->systemID = 3;
    u->closeSystems = std::vector<oo::SystemID>{1, 2};
    EXPECT_TRUE(u->neighboursToSystem(3) == (std::vector<oo::SystemID>{1, 2}));

    u->preloadPlanetTexturesForSystem(3);  // disabled: does nothing
  }
}

TEST(Universe, slice20DataAndTime) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->globalSettings = oo::PList(oo::PList::Dict{{"g", oo::PList("1")}});
    u->equipmentData = oo::PList(oo::PList::Array{oo::PList("e")});
    u->equipmentDataOutfitting =
        oo::PList(oo::PList::Array{oo::PList("o"), oo::PList("p")});
    EXPECT_TRUE(u->getGlobalSettings().get<std::string>("g") == "1");
    EXPECT_TRUE(u->getEquipmentData().count() == 1);
    EXPECT_TRUE(u->getEquipmentDataOutfitting().count() == 2);
    EXPECT_TRUE(u->getCommodityMarket() == nullptr);

    EXPECT_TRUE(u->timeDescription(90061) == "1 day 1 hour 1 minute 1 second");
    EXPECT_TRUE(u->timeDescription(2 * 86400 + 7200 + 120 + 2.5) ==
             "2 days 2 hours 2 minutes 2 seconds");
    EXPECT_TRUE(u->timeDescription(3600) ==
             "60 minutes");  // not more than an hour
    EXPECT_TRUE(u->timeDescription(0) == "");
  }
}

// Short time descriptions, sun skimmers, station
// markets. The words come from descriptions set in the member by hand (no plural
// rules: "%0" is the singular, "%1" the plural).
TEST(Universe, slice21ShortTimeAndMarkets) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    oo::PList::Dict words{{"contracts-no-time", oo::PList("no time")}};
    for (const char* unit : {"day", "hour", "minute", "second"}) {
      words[std::string("contracts-") + unit + "-word%0"] =
          oo::PList(std::string(unit));
      words[std::string("contracts-") + unit + "-word%1"] =
          oo::PList(std::string(unit) + "s");
    }
    u->_descriptions = oo::PList(std::move(words));

    EXPECT_TRUE(u->shortTimeDescription(0) == "no time");
    EXPECT_TRUE(u->shortTimeDescription(-5) == "no time");
    EXPECT_TRUE(u->shortTimeDescription(90061) ==
             "1 day 1 hour");  // two parts at most
    EXPECT_TRUE(u->shortTimeDescription(2 * 3600 + 5) == "2 hours 5 seconds");
    EXPECT_TRUE(u->shortTimeDescription(125) == "2 minutes 5 seconds");
    EXPECT_TRUE(u->shortTimeDescription(1) == "1 second");

    // No stations: no markets to save, and none to load into.
    const oo::PList saved = u->getStationMarkets();
    EXPECT_TRUE(saved.isArray() && saved.count() == 0);
    u->loadStationMarkets(oo::PList());
    u->loadStationMarkets(
        oo::PList(oo::PList::Array{oo::PList(oo::PList::Dict{})}));
  }
}

// Witchspace exit and sun-skim positions, beacons by
// code, script events to all ships, the GUIs and display flags. Trade-in values
// and brochures need the ship registry (the integration tests).
TEST(Universe, slice23PositionsAndLists) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    EXPECT_TRUE(HPvector_equal(u->getWitchspaceExitPosition(), kZeroHPVector));
    Quaternion q =
        u->getWitchspaceExitRotation();  // close to the identity, normalised
    EXPECT_TRUE(fabs(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z - 1.0) < 1e-5);
    EXPECT_TRUE(q.w > 0.9f);

    // No ship, or no sun: the origin.
    EXPECT_TRUE(HPvector_equal(u->getSunSkimStartPositionForShip(nullptr),
                            kZeroHPVector));
    EXPECT_TRUE(HPvector_equal(u->getSunSkimEndPositionForShip(nullptr),
                            kZeroHPVector));

    // No beacons.
    EXPECT_TRUE(u->listBeaconsWithCode("A").empty());
  }
}

TEST(Universe, slice23GUIsAndFlags) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    EXPECT_TRUE(u->getGui() == nullptr && u->commLogGUI() == nullptr &&
             u->messageGUI() == nullptr);

    u->setDisplayText(true);
    EXPECT_TRUE(u->getDisplayGUI() == true && u->displayGUI == true);
    u->setDisplayText(false);
    EXPECT_TRUE(!u->getDisplayGUI());
    u->setDisplayFPS(true);
    EXPECT_TRUE(u->getDisplayFPS());
    u->setDisplayFPS(false);
    EXPECT_TRUE(!u->getDisplayFPS());
    u->setAutoSaveNow(true);
    EXPECT_TRUE(u->autoSaveNow == true);
    u->autoSave = true;
    EXPECT_TRUE(u->getAutoSave());
  }
}

// Autosave, wireframe and detail levels, shaders,
// exceptions, speech (eSpeak and none), message logs, settings, session IDs.
// The setters that write the user's preferences
// (-setWireframeGraphics:, -setDetailLevel:) and the set-up that loads the
// game's files are left to the integration tests; their state is set in the members by
// hand.
TEST(Universe, slice24DetailAndLogs) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();

    u->detailLevel = oo::GraphicsDetail::kShaders;
    EXPECT_TRUE(u->getDetailLevel() == oo::GraphicsDetail::kShaders && u->useShaders() &&
             !u->reducedDetail());
    u->detailLevel = oo::GraphicsDetail::kMinimum;
    EXPECT_TRUE(u->reducedDetail() && !u->useShaders());
    u->wireframeGraphics = true;
    EXPECT_TRUE(u->getWireframeGraphics());

    u->setAutoSaveNow(true);
    EXPECT_TRUE(u->getAutoSaveNow());
    u->setAutoSaveNow(false);
    EXPECT_TRUE(!u->getAutoSaveNow());

    u->setPauseMessageVisible(true);
    EXPECT_TRUE(u->pauseMessageVisible());
    u->setPauseMessageVisible(false);
    EXPECT_TRUE(!u->pauseMessageVisible());
    u->setAutoCommLog(true);
    EXPECT_TRUE(u->_autoCommLog);
    u->setPermanentCommLog(false);
    u->setPermanentMessageLog(false);
    u->setAutoMessageLogBg(false);
    EXPECT_TRUE(!u->permanentCommLog() && !u->permanentMessageLog() &&
             !u->autoMessageLogBg());

    // Blocking remembers the player as stale.
    SetUpTestPlayer();
    u->setBlockJSPlayerShipProps(true);
    EXPECT_TRUE(u->blockJSPlayerShipProps());
    u->setBlockJSPlayerShipProps(false);
    EXPECT_TRUE(!u->blockJSPlayerShipProps());

    // A non-fatal exception is only logged; nil is ignored.
    const oo::Exception exception("OoliteSlice24Exception", "test");
    u->handleOoliteException(&exception);
    u->handleOoliteException(nullptr);
  }
}

#if OOLITE_ESPEAK
TEST(Universe, slice24Voices) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    oo::SpeechSynthesizer::shared().setVoiceNamesForTesting({"zero", "one", "two"});

    EXPECT_TRUE(u->nextVoice(0) == 1 && u->nextVoice(2) == 0);
    EXPECT_TRUE(u->prevVoice(1) == 0 && u->prevVoice(0) == 2);
    EXPECT_TRUE(u->voiceName(1) == "one" && u->voiceName(3) == "-");
    EXPECT_TRUE(u->voiceNumber("two") == 2 && u->voiceNumber("nine") == UINT_MAX);

    oo::SpeechSynthesizer::shared().setVoiceNamesForTesting({});
  }
}
#endif

// Reinitialising and the demo, the initial universe,
// random positions, removing entities, preloading sounds, wormhole population,
// graph dumps. The selectors only the private category declared are declared
// here, as test_Entity's (TestPrivate). Reinitialising and the initial universe
// need the whole game (the integration tests).

TEST(Universe, slice25RandomPositions) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    const double half = SCANNER_MAX_RANGE / 2;
    for (int i = 0; i < 20; i++) {
      float d = u->randomDistanceWithinScanner();
      EXPECT_TRUE(d >= -half && d < half);

      Vector v = u->randomPlaceWithinScannerFrom(make_vector(10, 20, 30),
                                                 make_vector(1, 0, 0), 100);
      EXPECT_TRUE(v.x >= 110 - half && v.x < 110 + half && v.y >= 20 - half &&
               v.y < 20 + half && v.z >= 30 - half && v.z < 30 + half);

      HPVector h = u->fractionalPositionFrom(make_HPvector(0, 0, 0),
                                             make_HPvector(1000, 0, 0), 0.5);
      EXPECT_TRUE(
          h.x >= 500 - SCANNER_MAX_RANGE && h.x <= 500 + SCANNER_MAX_RANGE &&
          fabs(h.y) <= SCANNER_MAX_RANGE && fabs(h.z) <= SCANNER_MAX_RANGE);
    }
  }
}

TEST(Universe, slice25ChooseStringAndWormholes) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    const oo::PList dict(oo::PList::Dict{
        {"one", oo::PList("only")},
        {"some", oo::PList(oo::PList::Array{oo::PList("a"), oo::PList("b")})},
        {"none", oo::PList(oo::PList::Array{})},
        {"number", oo::PList(3.0)},
    });
    EXPECT_TRUE(u->chooseStringForKey("one", dict) == "only");
    std::optional<std::string> some = u->chooseStringForKey("some", dict);
    EXPECT_TRUE(some == "a" || some == "b");
    EXPECT_TRUE(!u->chooseStringForKey("none", dict).has_value());
    EXPECT_TRUE(!u->chooseStringForKey("number", dict).has_value());
    EXPECT_TRUE(!u->chooseStringForKey("missing", dict).has_value());

    u->populateSpaceFromActiveWormholes();  // none: nothing to do
    EXPECT_TRUE(u->activeWormholes.empty());
  }
}

TEST(Universe, slice25DoRemoveEntity) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    Entity* a = MakeEntity(make_HPvector(0, 0, 0), 1);
    Entity* b = MakeEntity(make_HPvector(5, 0, 0), 1);
    SetSortedEntities(u, {a, b});
    a->zero_index = 0;
    b->zero_index = 1;
    u->entities.emplace_back(oo::Hold(a));
    u->entities.emplace_back(oo::Hold(b));

    EXPECT_TRUE(u->doRemoveEntity(a));
    EXPECT_TRUE(u->n_entities == 1 && SortedEntity(u, 0) == b &&
             SortedEntity(u, 1) == nullptr);
    EXPECT_TRUE(b->zero_index == 0 && a->zero_index == -1);
    EXPECT_TRUE(u->entities.size() == 1 && u->entities[0].get() == b);
    EXPECT_TRUE(
        !u->doRemoveEntity(a));  // gone already: not in the definitive list

    u->n_entities = 0;
    u->entities.clear();
  }
}

// Graph-viz references, localisation tools,
// planet-material pruning, condition scripts, the custom-sound categories of
// OOSound and OOSoundSource, description look-ups. Loading a condition
// script or a sound file needs the JavaScript engine and the game's files (the integration tests):
// here only what is missing.

TEST(Universe, slice26GraphVizAndTools) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
#if OO_LOCALIZATION_TOOLS
    std::string graphViz = "start\n";
    u->addNumericRefsInString("a [3] b %H", graphViz, "from", 10);
    EXPECT_TRUE(graphViz ==
             "start\n"
             "\tfrom -> n3_0 [color=\"0.300000,0.75,0.8\" lhead=cluster_3]\n"
             "\tfrom -> percent_H [color=\"0,0,0.45\"]\n");
    graphViz.clear();
    u->addNumericRefsInString("%I %R %J %G", graphViz, "x", 4);
    EXPECT_TRUE(graphViz ==
             "\tx -> percent_I [color=\"0,0,0.25\"]\n"
             "\tx -> percent_RN [color=\"0,0,0.65\"]\n"
             "\tx -> percent_J [color=\"0,0,0.75\"]\n"
             "\tx -> percent_G [color=\"0,0,0.85\"]\n");
    graphViz.clear();
    u->addNumericRefsInString("no refs [unclosed", graphViz, "x", 4);
    EXPECT_TRUE(graphViz.empty());

    u->runLocalizationTools();  // no --compile-sysdesc / --export-sysdesc:
                                // nothing
#endif

    u->prunePreloadingPlanetMaterials();  // none preloading
    EXPECT_TRUE(u->_preloadingPlanetMaterials.empty());
  }
}

TEST(Universe, slice26ConditionScriptsAndSounds) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->addConditionScripts(std::vector<std::string>());
    EXPECT_TRUE(u->conditionScripts.empty());
    EXPECT_TRUE(u->getConditionScript("slice26-missing.js") == nullptr);

    // A key with no custom sound makes no sound.
    u->customSounds = oo::PList(oo::PList::Dict{});
    EXPECT_TRUE(oo::SoundWithCustomSoundKey("[slice26-missing]") == nullptr);
  }
}

TEST(Universe, slice26PluralDescriptions) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    u->_descriptions = oo::PList(oo::PList::Dict{
        {"plural-rules", oo::PList(oo::PList::Array{oo::PList("=1")})},
        {"slice26-apple%0", oo::PList("apple")},
        {"slice26-apple%1", oo::PList("apples")},
        {"slice26-word", oo::PList("word")},
    });
    EXPECT_TRUE(oo::LookUpPluralDescriptionPRIV("slice26-apple", 1) == "apple");
    EXPECT_TRUE(oo::LookUpPluralDescriptionPRIV("slice26-apple", 3) == "apples");
    EXPECT_TRUE(oo::LookUpPluralDescriptionPRIV("slice26-apple", 0) == "apples");
    EXPECT_TRUE(oo::LookUpDescriptionPRIV("slice26-word") == "word");
    EXPECT_TRUE(oo::LookUpDescriptionPRIV("slice26-none") ==
             "slice26-none");  // the key itself
  }
}

// The ship library's up and down. The index is the one the end of the fly-out
// moves on from (it adds one), and -update: sets DEMO_FLY_OUT the frame after a
// press; the frame is played here by hand. A press while the ship is still
// flying out counts: two downs move two ships, two ups move two back, and the
// change under way is not restarted.
TEST(Universe, shipLibraryCountsEveryPress) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    oo::PList::Array ships;
    for (int i = 0; i < 5; i++) ships.push_back(oo::PList(oo::PList::Dict{}));
    u->demo_ships = oo::PList(oo::PList::Array{oo::PList(ships)});
    u->universal_time = 10.0;
    const auto showing = [u](std::size_t subindex) {
      u->demo_ship_index = 0;
      u->demo_ship_subindex = subindex;
      u->demo_stage = DEMO_SHOW_THING;
      u->demo_stage_time = u->universal_time + 300.0;
    };
    const auto nextFrameStartsFlyOut = [u]() {
      EXPECT_TRUE(u->demo_stage == DEMO_SHOW_THING &&
               u->demo_stage_time <= u->universal_time);
      u->demo_stage = DEMO_FLY_OUT;
      u->demo_stage_time = u->universal_time + 0.25;
    };

    // One down: the fly-out's end lands on ship 1.
    showing(0);
    u->selectIntro2Next();
    nextFrameStartsFlyOut();
    EXPECT_TRUE(u->demo_ship_subindex + 1 == 1);

    // A second down during the fly-out: it lands on ship 2, at the same time.
    u->selectIntro2Next();
    EXPECT_TRUE(u->demo_stage == DEMO_FLY_OUT);
    EXPECT_TRUE(u->demo_stage_time == u->universal_time + 0.25);
    EXPECT_TRUE((u->demo_ship_subindex + 1) % 5 == 2);

    // Two downs before the frame that starts the fly-out: also two ships.
    showing(0);
    u->selectIntro2Next();
    u->selectIntro2Next();
    nextFrameStartsFlyOut();
    EXPECT_TRUE((u->demo_ship_subindex + 1) % 5 == 2);

    // One up from ship 3 lands on ship 2; a second during the fly-out on 1.
    showing(3);
    u->selectIntro2Previous();
    nextFrameStartsFlyOut();
    EXPECT_TRUE((u->demo_ship_subindex + 1) % 5 == 2);
    u->selectIntro2Previous();
    EXPECT_TRUE(u->demo_stage == DEMO_FLY_OUT);
    EXPECT_TRUE((u->demo_ship_subindex + 1) % 5 == 1);

    // Up from ship 0 wraps to the last ship, and down from the last to 0.
    showing(0);
    u->selectIntro2Previous();
    nextFrameStartsFlyOut();
    EXPECT_TRUE((u->demo_ship_subindex + 1) % 5 == 4);
    showing(4);
    u->selectIntro2Next();
    nextFrameStartsFlyOut();
    EXPECT_TRUE((u->demo_ship_subindex + 1) % 5 == 0);

    // A press while the next ship flies in starts a new change.
    showing(0);
    u->demo_stage = DEMO_FLY_IN;
    u->demo_stage_time = u->universal_time + 0.4;
    u->selectIntro2Next();
    nextFrameStartsFlyOut();
    EXPECT_TRUE((u->demo_ship_subindex + 1) % 5 == 1);
  }
}

// A press in the ship library shows the next ship on the next frame: the
// fly-out it starts ends at once, so the swap does not wait 0.25 s. A ship
// left on show long enough to move on by itself still flies out.
TEST(Universe, shipLibraryPressSwapsShipAtOnce) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    oo::PList::Array ships;
    for (int i = 0; i < 5; i++) ships.push_back(oo::PList(oo::PList::Dict{}));
    u->demo_ships = oo::PList(oo::PList::Array{oo::PList(ships)});
    u->universal_time = 10.0;

    // Down, up, and a change of class each end the fly-out at once.
    for (int press = 0; press < 4; press++) {
      u->demo_ship_index = 0;
      u->demo_ship_subindex = 0;
      u->demo_stage = DEMO_SHOW_THING;
      u->demo_stage_time = u->universal_time + 300.0;
      if (press == 0) u->selectIntro2Next();
      if (press == 1) u->selectIntro2Previous();
      if (press == 2) u->selectIntro2NextCategory();
      if (press == 3) u->selectIntro2PreviousCategory();
      u->startDemoFlyOut();
      EXPECT_TRUE(u->demo_stage == DEMO_FLY_OUT);
      EXPECT_TRUE(u->demo_stage_time <= u->universal_time);
    }

    // Shown for its 300 s with no press: it flies out for 0.25 s.
    u->demo_stage = DEMO_SHOW_THING;
    u->demo_stage_time = u->universal_time;
    u->startDemoFlyOut();
    EXPECT_TRUE(u->demo_stage == DEMO_FLY_OUT);
    EXPECT_TRUE(u->demo_stage_time == u->universal_time + 0.25);
  }
}

// The ship library's demo ship moves between stage changes: it leaves at its
// velocity while flying out (the entity update never moves a
// STATUS_COCKPIT_DISPLAY ship, so nothing else does), comes in from
// demo_start_z towards its destination while flying in, and stays put while
// shown.
TEST(Universe, shipLibraryDemoShipMovesBetweenStages) {
  {
    oo::AutoreleaseScope scope;
    Universe* u = NewUniverse();
    ShipEntity* ship = new ShipEntity();  // never released
    ship->setStatus(oo::EntityStatus::kCockpitDisplay);
    u->demo_ship = ship;

    // Flying out: 0.1 s at 1000 per second moves it 100 further away.
    ship->setPosition(make_HPvector(0, 0, 50));
    ship->setVelocity(make_vector(0, 0, 1000));
    u->demo_stage = DEMO_FLY_OUT;
    u->animateDemoShip(0.1);
    EXPECT_TRUE(ship->position.z > 149.9 && ship->position.z < 150.1);

    // Shown: it stays where it is.
    u->demo_stage = DEMO_SHOW_THING;
    u->animateDemoShip(0.1);
    EXPECT_TRUE(ship->position.z > 149.9 && ship->position.z < 150.1);

    // Flying in: halfway through the 0.4 s stage it is halfway from 600 to 10.
    ship->setVelocity(kZeroVector);
    ship->setDestination(make_HPvector(0, 0, 10));
    u->demo_start_z = 600;
    u->demo_start_time = 20.0;
    u->universal_time = 20.2;
    u->demo_stage = DEMO_FLY_IN;
    u->animateDemoShip(0.016);
    EXPECT_TRUE(ship->position.z > 304.9 && ship->position.z < 305.1);

    // No demo ship: nothing to move.
    u->demo_ship = nullptr;
    u->demo_stage = DEMO_FLY_OUT;
    u->animateDemoShip(0.1);
  }
}
