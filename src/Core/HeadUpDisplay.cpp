/*

HeadUpDisplay.m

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

#include "HeadUpDisplay.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Color.h"
#include "ConstToString.h"
#include "Crosshairs.h"
#include "Description.h"
#include "EncodingConverter.h"
#include "Foundation.h"
#include "GameController.h"
#include "GuiDisplayGen.h"
#include "JoystickManager.h"
#include "OOJavaScriptEngine.h"
#include "PlanetEntity.h"
#include "PlayerEntity.h"
#include "PolygonSprite.h"
#include "QuiriumCascadeEntity.h"
#include "ResourceManager.h"
#include "StringExpander.h"
#include "StringParsing.h"
#include "SunEntity.h"
#include "Texture.h"
#include "TextureSprite.h"
#include "Trumble.h"
#include "Universe.h"
#include "VisualEffectEntity.h"
#include "oofnd/Exception.hpp"
#include "oofnd/Log.hpp"
#include "oofnd/PList.hpp"
#include "oofnd/String.hpp"
#include "oofnd/objc/Assert.h"

constexpr double ONE_SIXTEENTH = 0.0625;
constexpr double ONE_SIXTYFOURTH = 0.015625;
constexpr double DEFAULT_OVERALL_ALPHA = 0.75;
// 0.13 is an inherited magic number
constexpr double GLYPH_SCALE_FACTOR = 0.13;
#define IDENTIFY_SCANNER_LOLLIPOPS (0 && OOLITE_DEBUG)

constexpr auto NOT_DEFINED = INFINITY;

/* Convenience macros to make set-colour-or-default quicker. 'info' must be the
 * configuration (an oo::PList) and 'alpha' must be the overall alpha or these
 * won't work */
#define DO_SET_COLOR(t, d) SetGLColourFromInfo(info, t, d, alpha)
#define SET_COLOR(d) DO_SET_COLOR(COLOR_KEY, d)
#define SET_COLOR_LOW(d) DO_SET_COLOR(COLOR_KEY_LOW, d)
#define SET_COLOR_MEDIUM(d) DO_SET_COLOR(COLOR_KEY_MEDIUM, d)
#define SET_COLOR_HIGH(d) DO_SET_COLOR(COLOR_KEY_HIGH, d)
#define SET_COLOR_CRITICAL(d) DO_SET_COLOR(COLOR_KEY_CRITICAL, d)
#define SET_COLOR_SURROUND(d) DO_SET_COLOR(COLOR_KEY_SURROUND, d)

struct CachedInfo {
  float x, y, x0, y0;
  float width, height, alpha;
};

// A dial: a member called by name with its hud.plist entry.
namespace oo {

using HUDDial = void (HeadUpDisplay::*)(const oo::PList& info);

/*	One legend, dial or MFD. Was an array tuple [info, boxed CachedInfo,
   boxed SEL, selector name]; the widget lists are std::vectors
   of these, in the same order, filled only while the HUD is initialised.
*/
struct HUDWidget {
  oo::PList info;  // the hud.plist entry
  struct CachedInfo cache;
  bool hasCache;  // NO only for an MFD whose info was not a dictionary (below)
  HUDDial dial;   // dials only: the member the selector names (DialNamed())
  std::string selectorString;  // dials only
  std::shared_ptr<TextureSprite>
      sprite;  // legends only: the image legend's sprite
};

}  // namespace oo

namespace {

// Spec 008 FR-016: the HUD is laid out in the HUD area, but a marker over an
// object in space (target reticle, waypoint) is placed through the space
// view's projection, which covers the whole window. While one is alive, the
// viewport and projection are the whole window's, as the HUD had them before
// the HUD area existed; both are put back afterwards.
class MarkersInWholeWindow {
 public:
  MarkersInWholeWindow() {
    OOGL(glGetIntegerv(GL_VIEWPORT, _viewport));
    MyOpenGLView* view =
        UNIVERSE != nullptr ? UNIVERSE->getGameView() : nullptr;
    const NSSize size = view != nullptr ? view->backingViewSize() : NSSize{};
    if (size.width <= 0 || size.height <= 0) return;
    OOGL(glViewport(0, 0, static_cast<GLsizei>(size.width),
                    static_cast<GLsizei>(size.height)));
    const double aspect = size.height / size.width;
    oo::GLPushProjection();
    oo::GLResetProjection();
    oo::GLFrustum(-0.5, 0.5, -aspect * 0.5, aspect * 0.5, 1.0, MAX_CLEAR_DEPTH);
    _pushed = true;
  }

  ~MarkersInWholeWindow() {
    if (_pushed) oo::GLPopProjection();
    OOGL(glViewport(_viewport[0], _viewport[1], _viewport[2], _viewport[3]));
  }

  MarkersInWholeWindow(const MarkersInWholeWindow&) = delete;
  MarkersInWholeWindow& operator=(const MarkersInWholeWindow&) = delete;

 private:
  GLint _viewport[4] = {};
  bool _pushed = false;
};

const oo::HUDWidget* sCurrentDrawItem;

// Spec 008: the scene direction of the marker hudRotateViewpointForVirtualDepth
// last placed, and the primary reticle's record for the debug read.
oo::Direction sLastMarkerSceneDirection{0, 0, 1};
bool sHaveReticle = false;
double sReticleWindow[2] = {};
oo::Direction sReticleSceneDirection{0, 0, 1};

/*	The current widget's cached geometry. An MFD entry that is not a
   dictionary was a tuple built with arrayWithObjects: starting at its nil info,
   i.e. an empty array, and reading its cache raised this exception (caught by
   Universe's render loop); keep that.
*/
void GetCurrentCachedInfo(struct CachedInfo* cached) {
  if (!sCurrentDrawItem->hasCache) [[unlikely]] {
    oo::RaiseException(oo::RangeException,
                       "Index 1 is out of range 0 (in 'objectAtIndex:')");
  }
  *cached = sCurrentDrawItem->cache;
}

void AddHUDWidget(std::vector<oo::HUDWidget>& widgets, const oo::PList& info,
                  const struct CachedInfo* cache, oo::HUDDial dial,
                  const std::string& selectorString) {
  widgets.push_back(
      oo::HUDWidget{info, *cache, !info.isNull(), dial, selectorString, {}});
}

/*	The dials by selector name, one per dial member, so a whitelisted name
   that is not here is still "not implemented".
*/
const struct {
  std::string_view name;
  oo::HUDDial dial;
} kDials[] = {
    {"drawSurround:", &HeadUpDisplay::drawSurround},
    {"drawGreenSurround:", &HeadUpDisplay::drawGreenSurround},
    {"drawYellowSurround:", &HeadUpDisplay::drawYellowSurround},
    {"drawScanner:", &HeadUpDisplay::drawScanner},
    {"drawScannerZoomIndicator:", &HeadUpDisplay::drawScannerZoomIndicator},
    {"drawCompass:", &HeadUpDisplay::drawCompass},
    {"drawAegis:", &HeadUpDisplay::drawAegis},
    {"drawTargetReticle:", &HeadUpDisplay::drawTargetReticle},
    {"drawWaypoints:", &HeadUpDisplay::drawWaypoints},
    {"drawCustomBar:", &HeadUpDisplay::drawCustomBar},
    {"drawCustomText:", &HeadUpDisplay::drawCustomText},
    {"drawCustomIndicator:", &HeadUpDisplay::drawCustomIndicator},
    {"drawCustomLight:", &HeadUpDisplay::drawCustomLight},
    {"drawCustomImage:", &HeadUpDisplay::drawCustomImage},
    {"drawSpeedBar:", &HeadUpDisplay::drawSpeedBar},
    {"drawRollBar:", &HeadUpDisplay::drawRollBar},
    {"drawPitchBar:", &HeadUpDisplay::drawPitchBar},
    {"drawYawBar:", &HeadUpDisplay::drawYawBar},
    {"drawEnergyGauge:", &HeadUpDisplay::drawEnergyGauge},
    {"drawForwardShieldBar:", &HeadUpDisplay::drawForwardShieldBar},
    {"drawAftShieldBar:", &HeadUpDisplay::drawAftShieldBar},
    {"drawFuelBar:", &HeadUpDisplay::drawFuelBar},
    {"drawWitchspaceDestination:", &HeadUpDisplay::drawWitchspaceDestination},
    {"drawCabinTempBar:", &HeadUpDisplay::drawCabinTempBar},
    {"drawWeaponTempBar:", &HeadUpDisplay::drawWeaponTempBar},
    {"drawAltitudeBar:", &HeadUpDisplay::drawAltitudeBar},
    {"drawMissileDisplay:", &HeadUpDisplay::drawMissileDisplay},
    {"drawStatusLight:", &HeadUpDisplay::drawStatusLight},
    {"drawClock:", &HeadUpDisplay::drawClock},
    {"drawPrimedEquipment:", &HeadUpDisplay::drawPrimedEquipment},
    {"drawASCTarget:", &HeadUpDisplay::drawASCTarget},
    {"drawWeaponsOfflineText:", &HeadUpDisplay::drawWeaponsOfflineText},
    {"drawFPSInfoCounter:", &HeadUpDisplay::drawFPSInfoCounter},
    {"drawScoopStatus:", &HeadUpDisplay::drawScoopStatus},
    {"drawStickSensitivityIndicator:",
     &HeadUpDisplay::drawStickSensitivityIndicator},
    {"drawTrumbles:", &HeadUpDisplay::drawTrumbles},
};

// The dial member a selector names; nullptr if the HUD has none
// (-respondsToSelector: was NO).
oo::HUDDial DialNamed(std::string_view name) {
  for (const auto& entry : kDials) {
    if (entry.name == name) return entry.dial;
  }
  return nullptr;
}

void ReleaseHUDWidgets(std::vector<oo::HUDWidget>& widgets) { widgets.clear(); }

/*	A string from the configuration, nullopt where oo_stringForKey: gave
   nil: the key is absent, or its value is neither a string nor a number (a
   number reads as its -stringValue).
*/
std::optional<std::string> OptionalStringIn(const oo::PList& info,
                                            std::string_view key) {
  const oo::PList* value = info.find(key);
  if (value == nullptr || !(value->isString() || value->isNumber()))
    return std::nullopt;
  return info.get<std::string>(key);
}

/*	A value from the configuration, a null PList where the key is absent,
   for OOColor::colorWithDescription() (null gives null).
*/
oo::PList PListForKeyIn(const oo::PList& info, std::string_view key) {
  const oo::PList* value = info.find(key);
  return (value != nullptr) ? *value : oo::PList();
}

/*	A string element of an array, nullopt where oo_stringAtIndex: gave nil
   (past the end, or neither a string nor a number).
*/
std::optional<std::string> OptionalStringAt(const oo::PList& array,
                                            std::size_t index) {
  const oo::PList* value = array.at(index);
  if (value == nullptr || !(value->isString() || value->isNumber()))
    return std::nullopt;
  return array.at<std::string>(index);
}

/*	-objectAtIndex: on the reticle colours. They are built as
   +arrayWithObjects: built them, stopping at the first colour that did not
   parse, so the list may be short; an index past its end raised, and still
   does, with the same text.
*/
oo::Color* ReticleColorAt(const std::vector<std::shared_ptr<oo::Color>>& colors,
                          std::size_t index) {
  if (index >= colors.size()) [[unlikely]] {
    oo::RaiseException(oo::RangeException,
                       "Index %zu is out of range %zu (in 'objectAtIndex:')",
                       static_cast<std::size_t>(index),
                       static_cast<std::size_t>(colors.size()));
  }
  return colors[index].get();
}

}  // namespace

inline float useDefined(float val, float validVal) {
  return (val == NOT_DEFINED) ? validVal : val;
}

static void DrawSpecialOval(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                            GLfloat step, GLfloat* color4v);

namespace {
void SetGLColourFromInfo(const oo::PList& info, std::string_view key,
                         const GLfloat defaultColor[4], GLfloat alpha);
void GetRGBAArrayFromInfo(const oo::PList& info, GLfloat ioColor[4]);
}  // namespace

static void hudDrawIndicatorAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                               GLfloat amount);
static void hudDrawMarkerAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                            GLfloat amount);
static void hudDrawBarAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                         GLfloat amount);
static void hudDrawSurroundAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz);
static void hudDrawStatusIconAt(int x, int y, int z, NSSize siz);

namespace {
void hudDrawReticleOnTarget(
    Entity* target, PlayerEntity* player1, GLfloat z1, GLfloat alpha,
    bool reticleTargetSensitive, oo::PList* propertiesReticleTargetSensitive,
    bool colourFromScannerColour, bool showText, const oo::PList& info,
    const std::vector<std::shared_ptr<oo::Color>>& reticleColors);
}  // namespace

namespace {
void hudDrawWaypoint(Entity* waypoint, PlayerEntity* player1, GLfloat z1,
                     GLfloat alpha, bool selected, GLfloat scale);
}  // namespace

static void hudRotateViewpointForVirtualDepth(PlayerEntity* player1, Vector p1);
static void drawScannerGrid(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                            oo::ViewID v_dir, GLfloat thickness, GLfloat zoom,
                            bool nonlinear, bool minimalistic);
static GLfloat nonlinearScannerFunc(GLfloat distance, GLfloat zoom,
                                    GLfloat scale);
static void GLDrawNonlinearCascadeWeapon(GLfloat x, GLfloat y, GLfloat z,
                                         NSSize siz, Vector centre,
                                         GLfloat radius, GLfloat zoom,
                                         GLfloat alpha);

// The text engine's font texture, made by the first text drawn. The holder is
// never deleted, so exit(0) frees no texture after the GL context has gone.
static std::shared_ptr<oo::Texture>& FontTexture() {
  static std::shared_ptr<oo::Texture>& texture =
      *new std::shared_ptr<oo::Texture>();
  return texture;
}

// The text engine's encoding converter, made by the first text drawn. The
// holder is never deleted, so exit(0) runs no destructor for it after the
// logger has gone.
static std::unique_ptr<oo::EncodingConverter>& EncodingConverter() {
  static std::unique_ptr<oo::EncodingConverter>& converter =
      *new std::unique_ptr<oo::EncodingConverter>();
  return converter;
}

static std::string distance_unit;

constexpr oo::TextureFlags kFontTextureOptions =
    oo::TextureFlags::kMinFilterMipMap | oo::TextureFlags::kMagFilterLinear |
    oo::TextureFlags::kNoShrink | oo::TextureFlags::kAlphaMask;

static const GLfloat red_color[4] = {1.0, 0.0, 0.0, 1.0};
static const GLfloat redplus_color[4] = {1.0, 0.0, 0.5, 1.0};
static const GLfloat yellow_color[4] = {1.0, 1.0, 0.0, 1.0};
static const GLfloat green_color[4] = {0.0, 1.0, 0.0, 1.0};
static const GLfloat darkgreen_color[4] = {0.0, 0.75, 0.0, 1.0};
static const GLfloat blue_color[4] = {0.0, 0.0, 1.0, 1.0};
static const GLfloat black_color[4] = {0.0, 0.0, 0.0, 1.0};
static const GLfloat lightgray_color[4] = {0.25, 0.25, 0.25, 1.0};
static std::array<float, 256> sGlyphWidths = {};

static float sF6KernGovt;
static float sF6KernTL;
static bool _compassUpdated;

static GLfloat drawCharacterQuad(uint8_t chr, GLfloat x, GLfloat y, GLfloat z,
                                 NSSize siz);

static void InitTextEngine();

namespace {
void prefetchData(const oo::PList& info, struct CachedInfo* data);
}  // namespace

inline void GLColorWithOverallAlpha(const GLfloat* color, GLfloat alpha) {
  // NO OOGL(), this is called within immediate mode blocks.
  glColor4f(color[0], color[1], color[2], color[3] * alpha);
}

//------------------------------------------------------------------------------------//
//	The class shell: HeadUpDisplay's members. The drawing follows.

HeadUpDisplay::HeadUpDisplay() = default;

HeadUpDisplay::~HeadUpDisplay() {
  ReleaseHUDWidgets(legendArray);
  ReleaseHUDWidgets(dialArray);
  ReleaseHUDWidgets(mfdArray);
}

void HeadUpDisplay::initWithDictionary(
    const oo::PList& hudinfo, const std::optional<std::string>& hudFileName) {
  unsigned i;
  bool isCompassToBeDrawn = false;
  bool areTrumblesToBeDrawn = false;
  const oo::PList& info = hudinfo;

  lineWidth = 1.0;

  if (FontTexture() == nullptr) InitTextEngine();

  deferredHudName
      // if engaged, it means that we have a deferred HUD which is to be drawn
      // at first available opportunity
      .reset();
  hudName = hudFileName;

  // init arrays
  dialArray.reserve(16);
  legendArray.reserve(16);
  mfdArray.reserve(8);

  _reticleColors.clear();
  bool reticleColorsSet = false;

  // populate arrays
  const oo::PList* dials = info.get<oo::PList::Array>(kDialsKey);
  const oo::PList noEntry;  // an entry that is not a dictionary, as nil was
  for (i = 0; dials != nullptr && i < dials->count(); i++) {
    const oo::PList* dialEntry = dials->at<oo::PList::Dict>(i);
    const oo::PList& dial_info = (dialEntry != nullptr) ? *dialEntry : noEntry;
    if (!areTrumblesToBeDrawn &&
        dial_info.get<std::string>(kSelectorKey) == "drawTrumbles:")
      areTrumblesToBeDrawn = true;
    if (!isCompassToBeDrawn &&
        dial_info.get<std::string>(kSelectorKey) == "drawCompass:")
      isCompassToBeDrawn = true;
    if (dial_info.get<std::string>(kSelectorKey) == "drawTargetReticle:") {
      oo::PList targetColor = PListForKeyIn(dial_info, "target_rgba");
      oo::PList targetSensitiveColor =
          PListForKeyIn(dial_info, "target_sensitive_rgba");
      oo::PList wormholeColor = PListForKeyIn(dial_info, "wormhole_rgba");
      if (targetColor.isNull()) targetColor = oo::PList("greenColor");
      if (targetSensitiveColor.isNull())
        targetSensitiveColor = oo::PList("redColor");
      if (wormholeColor.isNull()) wormholeColor = oo::PList("cyanColor");
      std::shared_ptr<oo::Color> colors[3] = {
          oo::Color::colorWithDescription(targetColor),
          oo::Color::colorWithDescription(targetSensitiveColor),
          oo::Color::colorWithDescription(wormholeColor)};
      _reticleColors.clear();
      for (const std::shared_ptr<oo::Color>& color : colors) {
        if (color == nullptr)
          break;  // the list stops at the first nil, as +arrayWithObjects: did
        _reticleColors.push_back(color);
      }
      reticleColorsSet = true;
    }
    addDial(dial_info);
  }

  // reticle colors should be set at this point, but just be safe in case they
  // are not
  if (!reticleColorsSet) {
    _reticleColors = {oo::Color::greenColor(), oo::Color::redColor(),
                      oo::Color::cyanColor()};
  }

  if (!areTrumblesToBeDrawn) {
    // naughty - a hud with no built-in drawTrumbles:
    // - one must be added!
    const oo::PList trumble_dial_info(oo::PList::Dict{
        {std::string(kSelectorKey), oo::PList(std::string("drawTrumbles:"))}});
    addDial(trumble_dial_info);
  }

  _compassActive = isCompassToBeDrawn;

  _lastWeaponType = nullptr;

  const oo::PList* legends = info.get<oo::PList::Array>(kLegendsKey);
  for (i = 0; legends != nullptr && i < legends->count(); i++) {
    const oo::PList* legend = legends->at<oo::PList::Dict>(i);
    addLegend((legend != nullptr) ? *legend : noEntry);
  }

  const oo::PList* mfds = info.get<oo::PList::Array>(kMfdsKey);
  for (i = 0; mfds != nullptr && i < mfds->count(); i++) {
    const oo::PList* mfd = mfds->at<oo::PList::Dict>(i);
    addMFD((mfd != nullptr) ? *mfd : noEntry);
  }

  hudHidden = false;

  _hiddenSelectors.clear();

  hudUpdating = false;

  overallAlpha = info.get<float>("overall_alpha", DEFAULT_OVERALL_ALPHA);

  reticleTargetSensitive = info.get<bool>("reticle_target_sensitive", false);
  propertiesReticleTargetSensitive = oo::PList(oo::PList::Dict{
      {"isAccurate", oo::PList(true)},
      {"timeLastAccuracyProbabilityCalculation",
       oo::PList((UNIVERSE != nullptr ? UNIVERSE->getTime() : 0.0))}});

  cloakIndicatorOnStatusLight =
      info.get<bool>("cloak_indicator_on_status_light", true);

  allowBigGui = info.get<bool>("allow_big_gui", false);

  last_transmitter = NO_TARGET;

  crosshairDefinition.reset();

  std::optional<std::string> crossfile =
      OptionalStringIn(info, "crosshair_file");
  if (!crossfile.has_value()) {
    const oo::PList* crosshairs = info.get<oo::PList::Dict>("crosshairs");
    _crosshairOverrides = (crosshairs != nullptr) ? *crosshairs : oo::PList();
    crosshairDefinition.reset();
  } else {
    setCrosshairDefinition(*crossfile);
  }

  oo::PList crosshairColor = PListForKeyIn(info, "crosshair_color");
  if (crosshairColor.isNull()) crosshairColor = oo::PList("greenColor");
  _crosshairColor = oo::Color::colorWithDescription(crosshairColor);
  _crosshairScale = info.get<float>("crosshair_scale", 32.0f);
  _crosshairWidth = info.get<float>("crosshair_width", 1.5f);

  minimalistic_scanner = info.get<bool>("scanner_minimalistic", false);

  nonlinear_scanner = info.get<bool>("scanner_non_linear", false);
  scanner_ultra_zoom = info.get<bool>("scanner_ultra_zoom", false);

  distance_unit = OO_DESC("oolite-hud-distance-unit");
}

//------------------------------------------------------------------------------------//

void HeadUpDisplay::resetGui(::GuiDisplayGen* gui, const oo::PList& gui_info) {
  resetGuiPosition(gui, gui_info);

  NSSize siz = gui->size();
  int rht = static_cast<int>(gui->rowHeight());
  std::optional<std::string> title = gui->getTitle();
  if (gui_info.find(kWidthKey) != nullptr)
    siz.width = gui_info.get<float>(kWidthKey);
  if (gui_info.find(kHeightKey) != nullptr)
    siz.height = gui_info.get<float>(kHeightKey);
  if (gui_info.find(kRowHeightKey) != nullptr)
    rht = static_cast<int>(gui_info.get<float>(kRowHeightKey));
  if (gui_info.find(kTitleKey) != nullptr)
    title = OptionalStringIn(gui_info, kTitleKey);
  gui->resizeTo(siz, rht, title);
  if (gui_info.find(kBackgroundRgbaKey) != nullptr)
    gui->setBackgroundColor(oo::Color::colorFromString(
                                gui_info.get<std::string>(kBackgroundRgbaKey))
                                .get());
  if (gui_info.find(kAlphaKey) != nullptr)
    gui->setMaxAlpha(oo::Clamp_0_max_f(gui_info.get<float>(kAlphaKey), 1.0f));
  else
    gui->setMaxAlpha(1.0f);
}

void HeadUpDisplay::resetGuiPosition(::GuiDisplayGen* gui,
                                     const oo::PList& gui_info) {
  Vector pos = gui->getDrawPosition();
  if (gui_info.find(kXKey) != nullptr)
    pos.x = gui_info.get<float>(kXKey) +
            (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                 ? UNIVERSE->getGameView()->getX_offset()
                 : 0.0f) *
                gui_info.get<float>(kXOriginKey, 0.0);
  if (gui_info.find(kYKey) != nullptr)
    pos.y = gui_info.get<float>(kYKey) +
            (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                 ? UNIVERSE->getGameView()->getY_offset()
                 : 0.0f) *
                gui_info.get<float>(kYOriginKey, 0.0);

  gui->setDrawPosition(pos);
}

void HeadUpDisplay::resetGuis(const oo::PList& info) {
  // check for entries in hud.plist for message_gui and comm_log_gui
  // then resize and reposition them accordingly.

  ::GuiDisplayGen* gui =
      (UNIVERSE != nullptr ? UNIVERSE->messageGUI() : nullptr);
  // nullptr where nil was
  const oo::PList* gui_info = info.get<oo::PList::Dict>("message_gui");
  if (gui && gui_info != nullptr && gui_info->count() > 0) {
    /*
            If switching message guis, remember the last 2 message lines.
            Present GUI limitations make it impractical to transfer anything
            more...

            TODO: a more usable GUI code! - Kaks 2011.11.05
    */

    // text, colour, fade time - text, colour, fade time
    const oo::PList lastLines = gui->getLastLines();
    // a missing line counted as not empty
    bool line1 = OptionalStringAt(lastLines, 0) != "";
    resetGui(gui, *gui_info);

    bool permanent = gui_info->get<bool>("permanent", false);
    if (UNIVERSE != nullptr) UNIVERSE->setPermanentMessageLog(permanent);

    bool automaticBg = gui_info->get<bool>("background_automatic", true);
    if (UNIVERSE != nullptr) UNIVERSE->setAutoMessageLogBg(automaticBg);

    // set message gui text colors - one for standard messages, one for incoming
    // comms incoming comms message color must default to green for
    // compatibility with older huds that don't have this key
    gui->setTextColor(
        oo::Color::colorWithDescription(PListForKeyIn(*gui_info, "text_color"))
            .get());
    std::shared_ptr<oo::Color> textCommsColor = oo::Color::colorWithDescription(
        PListForKeyIn(*gui_info, "text_comms_color"));
    if (!textCommsColor) textCommsColor = oo::Color::greenColor();
    gui->setTextCommsColor(textCommsColor.get());

    if (line1) {
      gui->printLongText(
          OptionalStringAt(lastLines, 0), oo::GUIAlignment::kCenter,
          oo::Color::colorFromString(lastLines.at<std::string>(1)).get(),
          (permanent ? 0.0 : lastLines.at<float>(2)), std::nullopt, nullptr);
    }
    if (lastLines.count() > 3 &&
        (line1 || OptionalStringAt(lastLines, 3) != "")) {
      gui->printLongText(
          OptionalStringAt(lastLines, 3), oo::GUIAlignment::kCenter,
          oo::Color::colorFromString(lastLines.at<std::string>(4)).get(),
          (permanent ? 0.0 : lastLines.at<float>(5)), std::nullopt, nullptr);
    }
  }

  if (gui_info != nullptr && gui_info->count() == 0) {
    // exists and it's empty. complete reset.
    if (gui != nullptr) {
      // messages to nil did nothing
      gui->setCurrentRow(8);
      gui->setDrawPosition(make_vector(0.0, -40.0, 640.0));
      gui->resizeTo(NSMakeSize(480, 160), 19, std::nullopt);
      gui->setCharacterSize(NSMakeSize(16, 20));  // narrow characters
      gui->setTextColor(oo::Color::yellowColor().get());
      gui->setTextCommsColor(oo::Color::greenColor().get());
    }
    if (UNIVERSE != nullptr) UNIVERSE->setPermanentMessageLog(false);
    if (UNIVERSE != nullptr) UNIVERSE->setAutoMessageLogBg(true);
  }

  if (gui != nullptr) gui->setAlpha(1.0f);  // message_gui is always visible.

  // And now set up the comms log

  gui = (UNIVERSE != nullptr ? UNIVERSE->commLogGUI() : nullptr);
  gui_info = info.get<oo::PList::Dict>("comm_log_gui");

  if (gui && gui_info != nullptr && gui_info->count() > 0) {
    if (UNIVERSE != nullptr)
      UNIVERSE->setAutoCommLog(gui_info->get<bool>("automatic", true));
    if (UNIVERSE != nullptr)
      UNIVERSE->setPermanentCommLog(gui_info->get<bool>("permanent", false));

    /*
            We need to repopulate the comms log after resetting it.

            At the moment the colour information is set on a per-line basis,
       rather than a per-text basis. A comms message can span multiple lines,
       and two consecutive messages can share the same colour, so trying to
       match the colour information from the GUI with each message won't work.

            Bottom line: colour information is lost on comms log gui reset.
            And yes, this is yet another reason for the following

            TODO: a more usable GUI code! - Kaks 2011.11.05
    */

    const std::vector<std::string>* liveLog =
        (PLAYER != nullptr ? PLAYER->getCommLog()
                           : static_cast<std::vector<std::string>*>(nullptr));
    const std::vector<std::string> cLog =
        (liveLog != nullptr) ? *liveLog : std::vector<std::string>();
    std::size_t i, commCount = cLog.size();

    resetGui(gui, *gui_info);

    for (i = 0; i < commCount; i++) {
      gui->printLongText(cLog[i], oo::GUIAlignment::kLeft, nullptr, 0.0,
                         std::nullopt, nullptr);
    }
  }

  if (gui_info != nullptr && gui_info->count() == 0) {
    // exists and it's empty. complete reset.
    if (UNIVERSE != nullptr) UNIVERSE->setAutoCommLog(true);
    if (UNIVERSE != nullptr) UNIVERSE->setPermanentCommLog(false);
    if (gui != nullptr) {
      // messages to nil did nothing
      gui->setCurrentRow(9);
      gui->setDrawPosition(make_vector(0.0, 180.0, 640.0));
      gui->resizeTo(NSMakeSize(360, 120), 12, std::nullopt);
      gui->setBackgroundColor(
          oo::Color::colorWithRed(0.0, static_cast<float>(0.05),
                                  static_cast<float>(0.45), 0.5)
              .get());
      gui->setTextColor(oo::Color::whiteColor().get());
      gui->printLongText(
          OO_DESC("communications-log-string"), oo::GUIAlignment::kCenter,
          oo::Color::yellowColor().get(), 0, std::nullopt, nullptr);
    }
  }

  if (gui == nullptr) return;  // messages to nil did nothing
  if ((UNIVERSE != nullptr ? UNIVERSE->permanentCommLog() : false)) {
    gui->stopFadeOuts();
    gui->setAlpha(1.0);
  } else {
    gui->setAlpha(0.0);
  }
}

std::optional<std::string> HeadUpDisplay::getHudName() { return hudName; }

void HeadUpDisplay::setHudName(const std::optional<std::string>& newHudName) {
  if (newHudName.has_value()) {
    hudName = newHudName;
  }
}

std::shared_ptr<oo::Color> HeadUpDisplay::reticleColorForIndex(
    std::size_t idx) {
  if (idx < _reticleColors.size()) {
    return _reticleColors[idx];
  }
  return nullptr;
}

bool HeadUpDisplay::setReticleColorForIndex(std::size_t idx,
                                            oo::Color* newColor) {
  if (newColor && idx < _reticleColors.size()) {
    _reticleColors[idx] = oo::share(newColor);
    return true;
  }
  return false;
}

GLfloat HeadUpDisplay::scannerZoom() { return scanner_zoom; }

void HeadUpDisplay::setScannerZoom(GLfloat value) { scanner_zoom = value; }

GLfloat HeadUpDisplay::getOverallAlpha() { return overallAlpha; }

void HeadUpDisplay::setOverallAlpha(GLfloat newAlphaValue) {
  overallAlpha = oo::Clamp_0_1_f(newAlphaValue);
}

bool HeadUpDisplay::getReticleTargetSensitive() {
  return reticleTargetSensitive;
}

void HeadUpDisplay::setReticleTargetSensitive(
    bool newReticleTargetSensitiveValue) {
  // ensure YES or NO.
  reticleTargetSensitive = !!newReticleTargetSensitiveValue;
}

oo::PList* HeadUpDisplay::getPropertiesReticleTargetSensitive() {
  return &propertiesReticleTargetSensitive;
}

bool HeadUpDisplay::isHidden() { return hudHidden; }

void HeadUpDisplay::setHidden(bool newValue) {
  hudHidden = !!newValue;  // ensure YES or NO
}

bool HeadUpDisplay::getAllowBigGui() { return allowBigGui || hudHidden; }

bool HeadUpDisplay::hasHidden(const std::optional<std::string>& selectorName) {
  if (!selectorName.has_value()) {
    return false;
  }
  return _hiddenSelectors.contains(*selectorName);
}

void HeadUpDisplay::setHiddenSelector(const std::string& selectorName,
                                      bool hide) {
  if (hide) {
    _hiddenSelectors.insert(selectorName);
  } else {
    _hiddenSelectors.erase(selectorName);
  }
}

void HeadUpDisplay::clearHiddenSelectors() { _hiddenSelectors.clear(); }

bool HeadUpDisplay::isCompassActive() { return _compassActive; }

void HeadUpDisplay::setCompassActive(bool newValue) {
  _compassActive = !!newValue;
}

bool HeadUpDisplay::isUpdating() { return hudUpdating; }

void HeadUpDisplay::setDeferredHudName(
    const std::optional<std::string>& newDeferredHudName) {
  deferredHudName = newDeferredHudName;
}

std::optional<std::string> HeadUpDisplay::getDeferredHudName() {
  return deferredHudName;
}

void HeadUpDisplay::addLegend(const oo::PList& info) {
  std::optional<std::string> imageName;
  std::shared_ptr<oo::Texture> texture;
  NSSize imageSize;
  std::shared_ptr<oo::TextureSprite> legendSprite;
  struct CachedInfo cache;

  // prefetch data associated with this legend
  prefetchData(info, &cache);

  imageName = OptionalStringIn(info, kImageKey);
  if (imageName.has_value()) {
    texture = oo::Texture::textureWithName(
        imageName, std::string("Images"),
        oo::TextureFlags::kDefaultOptions | oo::TextureFlags::kNoShrink,
        kOOTextureDefaultAnisotropy, kOOTextureDefaultLODBias);
    if (texture == nullptr) {
      OO_LOG_ERR(oo::kLogFileNotFound,
                 "HeadUpDisplay couldn't get an image texture name for {}",
                 *imageName);
      return;
    }

    imageSize = texture->dimensions();
    imageSize.width =
        info.get<float>(kWidthKey, static_cast<float>(imageSize.width));
    imageSize.height =
        info.get<float>(kHeightKey, static_cast<float>(imageSize.height));

    legendSprite = oo::TextureSprite::initWithTexture(texture.get(), imageSize);

    // add info and cache to the list; the widget holds the sprite
    AddHUDWidget(legendArray, info, &cache, nullptr, "");
    legendArray.back().sprite = legendSprite;
  } else if (OptionalStringIn(info, kTextKey).has_value()) {
    // add info and cache to the list
    AddHUDWidget(legendArray, info, &cache, nullptr, "");
  }
}

void HeadUpDisplay::addDial(const oo::PList& info) {
  static std::set<std::string> allowedSelectors;
  static bool allowedSelectorsLoaded = false;
  if (!allowedSelectorsLoaded) {
    const oo::PList whitelist = ResourceManager::whitelistDictionary();
    const oo::PList* dialMethods =
        whitelist.get<oo::PList::Array>("hud_dial_methods");
    // the set held what the array held; only strings can match a selector name
    for (std::size_t j = 0; dialMethods != nullptr && j < dialMethods->count();
         j++) {
      if (const std::string* name = dialMethods->at(j)->getIf<std::string>())
        allowedSelectors.insert(*name);
    }
    allowedSelectorsLoaded = true;
  }

  std::optional<std::string> selectorString =
      OptionalStringIn(info, kSelectorKey);
  if (!selectorString.has_value()) {
    OO_LOG_ERR("hud.dial.noSelector", "HUD dial in {} is missing selector.",
               hudName.value_or("(null)"));
    return;
  }

  if (!allowedSelectors.contains(*selectorString)) {
    OO_LOG_ERR("hud.dial.invalidSelector",
               "HUD dial in {} uses selector \"{}\" which is not in whitelist, "
               "and will be ignored.",
               hudName.value_or("(null)"), *selectorString);
    return;
  }

  // the dials are members, called by name through the dial table
  const oo::HUDDial dial = DialNamed(*selectorString);
  OOCAssert(dial != nullptr,
            "HUD dial in %s uses selector \"%s\" which is in whitelist, but "
            "not implemented.",
            hudName.value_or("(null)").c_str(), selectorString->c_str());

  //  handle the case above too, in case the assertion lets it through.
  if (dial == nullptr) {
    OO_LOG_ERR("hud.dial.invalidSelector",
               "HUD dial in {} uses selector \"{}\"  which is in whitelist, "
               "but not implemented, and will be ignored.",
               hudName.value_or("(null)"), *selectorString);
    return;
  }

  // valid dial, now prefetch data
  struct CachedInfo cache;
  prefetchData(info, &cache);
  // add info, cache, selector and selector name to the list
  AddHUDWidget(dialArray, info, &cache, dial, *selectorString);
}

void HeadUpDisplay::addMFD(const oo::PList& info) {
  struct CachedInfo cache;
  prefetchData(info, &cache);
  AddHUDWidget(mfdArray, info, &cache, nullptr, "");
}

std::size_t HeadUpDisplay::mfdCount() { return mfdArray.size(); }

std::optional<std::string> HeadUpDisplay::getCrosshairDefinition() {
  return crosshairDefinition;
}

bool HeadUpDisplay::checkPlayerInFlight() {
  return (PLAYER != nullptr ? PLAYER->isInSpace() : false) &&
         (PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) !=
             oo::EntityStatus::kDocking;
}

bool HeadUpDisplay::checkPlayerInSystemFlight() {
  ::oo::SunEntity* the_sun = (UNIVERSE != nullptr ? UNIVERSE->sun() : nullptr);
  ::oo::PlanetEntity* the_planet =
      (UNIVERSE != nullptr ? UNIVERSE->planet() : nullptr);

  return checkPlayerInFlight()     // be in the right mode
         && the_sun && the_planet  // and be in a system
         && !the_sun->goneNova();
}

bool HeadUpDisplay::minimalisticScanner() { return minimalistic_scanner; }

void HeadUpDisplay::setMinimalisticScanner(bool newValue) {
  minimalistic_scanner = !!newValue;
}

Vector HeadUpDisplay::nonlinearScannerScale(Vector V, GLfloat zoom,
                                            double scale) {
  oo::Scalar mag = magnitude(V);
  Vector unit = vector_normal(V);
  return vector_multiply_scalar(
      unit, nonlinearScannerFunc(mag, zoom, static_cast<GLfloat>(scale)));
}

bool HeadUpDisplay::nonlinearScanner() { return nonlinear_scanner; }

void HeadUpDisplay::setNonlinearScanner(bool newValue) {
  nonlinear_scanner = !!newValue;
}

bool HeadUpDisplay::scannerUltraZoom() { return scanner_ultra_zoom; }

void HeadUpDisplay::setScannerUltraZoom(bool newValue) {
  scanner_ultra_zoom = !!newValue;
}

void HeadUpDisplay::refreshLastTransmitter() {
  Entity* lt =
      (UNIVERSE != nullptr ? UNIVERSE->entityForUniversalID(
                                 static_cast<oo::UniversalID>(last_transmitter))
                           : nullptr);
  if ((lt == nullptr) || (!(lt->isShip))) return;
  ::ShipEntity* st = oo::ToShip(lt);
  if ((st != nullptr ? st->getMessageTime() : 0.0) <= 0.0)
    if (st != nullptr) st->setMessageTime(2.5);
}

void HeadUpDisplay::setLineWidth(GLfloat value) { lineWidth = value; }

GLfloat HeadUpDisplay::getLineWidth() { return lineWidth; }

/*
        SLOW_CODE
        As of 2012-09-13 (r5320), HUD rendering is taking 25%-30% of rendering
   time, or 15%-20% of game tick time, as tested on a couple of Macs using the
        default HUD and models. This could be worse - there used to be a note
   here saying 30%-40% of tick time - but could still improve.

        In a top-down perspective, of HUD rendering time, 67% is in -drawDials
   and 27% is in -drawLegends.

        Bottom-up, one profile shows:
        21.2%	OODrawString()
                        (Caching the glyph conversion here was a win, but
   caching geometry in vertex arrays/VBOs would be better.) 8.9%
   HeadUpDisplay::drawHUDItem() 5.1%	OOFloatFromObject (Reifying HUD info
   instead of parsing plists each frame would be a win.) 4.4%	hudDrawBarAt()
                        (Using fixed geometery and a vertex shader could help
   here, especially if bars are grouped together and drawn at once if possible.)
        4.3%	OOCrosshairs::render()
                        (Uses vertex arrays, but does more GL state manipulation
   than strictly necessary.)

*/
void HeadUpDisplay::renderHUD() {
  hudUpdating = true;

  OOVerifyOpenGLState();

  if ((_crosshairWidth * lineWidth) > 0) {
    OOGL(GLScaledLineWidth(_crosshairWidth * lineWidth));
    drawCrosshairs();
  }

  if (lineWidth > 0) {
    OOGL(GLScaledLineWidth(lineWidth));
    drawLegends();
  }

  drawDials();
  drawMFDs();
  oo::CheckOpenGLErrors("After drawing HUD");

  OOVerifyOpenGLState();

  hudUpdating = false;
}

void HeadUpDisplay::drawLegends() {
  /* Since the order of legend drawing is significant, this loop must be kept
   * as an incrementing one for compatibility with previous Oolite versions.
   * CIM: 28/9/12 */
  z1 = (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
            ? UNIVERSE->getGameView()->getDisplay_z()
            : 0.0f);
  std::size_t i, nLegends = legendArray.size();
  for (i = 0; i < nLegends; i++) {
    sCurrentDrawItem = &legendArray[i];
    drawLegend(sCurrentDrawItem->info);
  }
}

void HeadUpDisplay::drawDials() {
  z1 = (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
            ? UNIVERSE->getGameView()->getDisplay_z()
            : 0.0f);
  // reset drawScanner flag.
  _compassUpdated = false;

  // tight loop, we assume dialArray doesn't change in mid-draw.
  std::size_t i, nDials = dialArray.size();
  for (i = 0; i < nDials; i++) {
    sCurrentDrawItem = &dialArray[i];
    drawHUDItem(sCurrentDrawItem->info);
  }

  if (!_compassUpdated && _compassActive && checkPlayerInSystemFlight())
      [[unlikely]] {
    // compass gone / broken / disabled ?
    // trigger the targetChanged event with whom == null
    _compassActive = false;
    if (PLAYER != nullptr)
      PLAYER->doScriptEvent(
          OOJSID("compassTargetChanged"),
          {oo::PList(),
           oo::PList(oo::StringFromCompassMode(
               (PLAYER != nullptr
                    ? PLAYER->getCompassMode()
                    : oo::CompassMode{})))});  // null, as OONull gave
  }
}

void HeadUpDisplay::drawMFDs() {
  std::size_t i, nMFDs = mfdArray.size();
  std::optional<std::string> text;
  for (i = 0; i < nMFDs; i++) {
    text = (PLAYER != nullptr ? PLAYER->multiFunctionText(i)
                              : std::optional<std::string>());
    if (text.has_value()) {
      sCurrentDrawItem = &mfdArray[i];
      drawMultiFunctionDisplay(sCurrentDrawItem->info, *text, i);
    }
  }
}

void HeadUpDisplay::drawCrosshairs() {
  oo::ViewID viewID =
      (UNIVERSE != nullptr ? UNIVERSE->getViewDirection() : oo::ViewID{});
  oo::WeaponType weapon =
      (PLAYER != nullptr ? PLAYER->currentWeapon() : oo::WeaponType{});
  bool weaponsOnline = (PLAYER != nullptr ? PLAYER->weaponsOnline() : false);
  oo::PList ring;

  if (viewID == oo::ViewID::kCustom || overallAlpha == 0.0f ||
      !((PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) ==
            oo::EntityStatus::kInFlight ||
        (PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) ==
            oo::EntityStatus::kWitchspaceCountdown) ||
      (UNIVERSE != nullptr ? UNIVERSE->getDisplayGUI() : false)) {
    // Don't draw crosshairs
    return;
  }

  if (weapon != _lastWeaponType || overallAlpha != _lastOverallAlpha ||
      weaponsOnline != _lastWeaponsOnline) {
    _crosshairs = nullptr;
  }

  if (_crosshairs == nullptr) {
    GLfloat useAlpha = weaponsOnline ? overallAlpha : overallAlpha * 0.5f;

    // Make new crosshairs object
    ring = crosshairDefinitionForWeaponType(weapon);

    _crosshairs = std::make_unique<oo::Crosshairs>(
        ring, _crosshairScale, _crosshairColor.get(), useAlpha);
    _lastWeaponType = weapon;
    _lastOverallAlpha = useAlpha;
    _lastWeaponsOnline = weaponsOnline;
  }

  _crosshairs->render();
}

bool HeadUpDisplay::setCrosshairDefinition(const std::string& newDefinition) {
  // force crosshair redraw
  _crosshairs = nullptr;

  _crosshairOverrides = ResourceManager::dictionaryFromFilesNamed(
      newDefinition, std::string("Config"), true);
  // invalid file (none found, or empty)
  if (_crosshairOverrides.count() == 0) {
    _crosshairOverrides = ResourceManager::dictionaryFromFilesNamed(
        "crosshairs.plist", std::string("Config"), true);
    crosshairDefinition = "crosshairs.plist";
    return false;
  }
  crosshairDefinition = newDefinition;
  return true;
}

oo::PList HeadUpDisplay::crosshairDefinitionForWeaponType(
    oo::WeaponType weapon) {
  std::string weaponName;
  std::string weaponName2;
  static oo::PList crosshairDefs;  // null until loaded
  const oo::PList* result = nullptr;

  /*	Search order:
   (hud.plist).crosshairs.WEAPON_NAME
   (hud.plist).crosshairs.OTHER
   (crosshairs.plist).WEAPON_NAME
   (crosshairs.plist).OTHER
   */

  weaponName = oo::StringFromWeaponType(weapon).value_or("");
  weaponName2 = weaponName.substr(3);  // strip "EQ_"
  result = _crosshairOverrides.get<oo::PList::Array>(weaponName);
  if (result == nullptr) {
    result = _crosshairOverrides.get<oo::PList::Array>(weaponName2);
  }
  if (result == nullptr)
    result = _crosshairOverrides.get<oo::PList::Array>("OTHER");
  if (result == nullptr) {
    if (crosshairDefs.isNull()) {
      crosshairDefs = ResourceManager::dictionaryFromFilesNamed(
          "crosshairs.plist", std::string("Config"), true);
    }

    result = crosshairDefs.get<oo::PList::Array>(weaponName);
    if (result == nullptr) {
      result = crosshairDefs.get<oo::PList::Array>(weaponName2);
    }
    if (result == nullptr)
      result = crosshairDefs.get<oo::PList::Array>("OTHER");
  }

  return (result != nullptr) ? *result : oo::PList();
}

void HeadUpDisplay::drawLegend(const oo::PList& info) {
  // check if equipment is required
  std::optional<std::string> equipmentRequired =
      OptionalStringIn(info, kEquipmentRequiredKey);
  if (equipmentRequired.has_value() &&
      !(PLAYER != nullptr
            ? PLAYER->hasEquipmentItemProviding(*equipmentRequired)
            : false)) {
    return;
  }

  // check alert condition
  std::size_t alertMask = info.get<unsigned int>(kAlertConditionsKey, 15);
  // 1=docked, 2=green, 4=yellow, 8=red
  if (alertMask < 15) {
    oo::AlertCondition alertCondition =
        (PLAYER != nullptr ? PLAYER->getAlertCondition()
                           : oo::AlertCondition{});
    if (~alertMask & (1 << oo::ToUnderlying(alertCondition))) {
      return;
    }
  }

  bool viewOnly = info.get<bool>(kViewscreenKey, false);
  // 1=docked, 2=green, 4=yellow, 8=red
  if (viewOnly &&
      (PLAYER != nullptr ? PLAYER->guiScreen() : oo::GUIScreenID{}) !=
          oo::GUIScreenID::kMain) {
    return;
  }

  // check association with hidden dials
  if (hasHidden(OptionalStringIn(info, kDialRequiredKey))) {
    return;
  }

  // the sprite the legend's widget holds
  oo::TextureSprite* legendSprite = nullptr;
  std::optional<std::string> legendText;
  float x, y;
  NSSize size;
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  // if either x or y is missing, use 0 instead

  x = useDefined(cached.x, 0.0f) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0;
  y = useDefined(cached.y, 0.0f) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0;
  alpha *= cached.alpha;

  legendSprite = sCurrentDrawItem->sprite.get();
  if (legendSprite != nullptr) {
    legendSprite->blitCentredToX(x, y, z1, alpha);
  } else {
    legendText = OptionalStringIn(info, kTextKey);
    if (legendText.has_value()) {
      // randomly chosen default width & height
      size.width = useDefined(cached.width, 14.0f);
      size.height = useDefined(cached.height, 8.0f);
      SET_COLOR(green_color);
      if (info.get<int>("align") == 1) {
        oo::DrawStringAligned(*legendText, x, y, z1, size, true);
      } else {
        oo::DrawStringAligned(*legendText, x, y, z1, size, false);
      }
    }
  }
}

void HeadUpDisplay::drawHUDItem(const oo::PList& info) {
  std::optional<std::string> equipment =
      OptionalStringIn(info, kEquipmentRequiredKey);

  if (equipment.has_value() &&
      !(PLAYER != nullptr ? PLAYER->hasEquipmentItemProviding(*equipment)
                          : false)) {
    return;
  }

  // check alert condition
  std::size_t alertMask = info.get<unsigned int>(kAlertConditionsKey, 15);
  // 1=docked, 2=green, 4=yellow, 8=red
  if (alertMask < 15) {
    oo::AlertCondition alertCondition =
        (PLAYER != nullptr ? PLAYER->getAlertCondition()
                           : oo::AlertCondition{});
    if (~alertMask & (1 << oo::ToUnderlying(alertCondition))) {
      return;
    }
  }

  bool viewOnly = info.get<bool>(kViewscreenKey, false);

  // 1=docked, 2=green, 4=yellow, 8=red
  if (viewOnly &&
      (PLAYER != nullptr ? PLAYER->guiScreen() : oo::GUIScreenID{}) !=
          oo::GUIScreenID::kMain) {
    return;
  }

  if (hasHidden(sCurrentDrawItem->selectorString)) [[unlikely]] {
    return;
  }

  // use the dial stored during init; the dial is called by name with its
  // configuration, through the dial table.
  (this->*(sCurrentDrawItem->dial))(sCurrentDrawItem->info);
  oo::CheckOpenGLErrors([&]() -> std::string {
    return "HeadUpDisplay after drawHUDItem " +
           oo::DescriptionOf(sCurrentDrawItem->info);
  });

  OOVerifyOpenGLState();
}

void HeadUpDisplay::drawSurroundInternal(const oo::PList& /*info*/,
                                         const GLfloat color[4]) {
  // the geometry is the current item's cached info
  std::ptrdiff_t x, y;
  NSSize siz;
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  if (cached.x == NOT_DEFINED || cached.y == NOT_DEFINED ||
      cached.width == NOT_DEFINED || cached.height == NOT_DEFINED) {
    return;
  }

  x = static_cast<std::ptrdiff_t>(
      cached.x + (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                      ? UNIVERSE->getGameView()->getX_offset()
                      : 0.0f) *
                     cached.x0);
  y = static_cast<std::ptrdiff_t>(
      cached.y + (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                      ? UNIVERSE->getGameView()->getY_offset()
                      : 0.0f) *
                     cached.y0);
  siz.width = useDefined(cached.width, WEAPONSOFFLINETEXT_WIDTH);
  siz.height = useDefined(cached.height, WEAPONSOFFLINETEXT_HEIGHT);
  alpha *= cached.alpha;

  // draw the surround
  GLColorWithOverallAlpha(color, alpha);
  hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz);
}

void HeadUpDisplay::drawSurround(const oo::PList& info) {
  GLfloat itemColor[4] = {0.0f, 1.0f, 0.0f, 1.0f};
  oo::PList colorDesc = PListForKeyIn(info, COLOR_KEY);
  if (!colorDesc.isNull()) {
    std::shared_ptr<oo::Color> color =
        oo::Color::colorWithDescription(colorDesc);
    if (color != nullptr) {
      itemColor[0] = color->redComponent();
      itemColor[1] = color->greenComponent();
      itemColor[2] = color->blueComponent();
    }
  }

  drawSurroundInternal(info, itemColor);
}

void HeadUpDisplay::drawGreenSurround(const oo::PList& info) {
  drawSurroundInternal(info, green_color);
}

void HeadUpDisplay::drawYellowSurround(const oo::PList& info) {
  drawSurroundInternal(info, yellow_color);
}

void HeadUpDisplay::drawMultiFunctionDisplay(const oo::PList& info,
                                             const std::string& text,
                                             std::size_t index) {
  ::PlayerEntity* player1 = PLAYER;
  struct CachedInfo cached;
  std::ptrdiff_t i, x, y;
  NSSize siz, tmpsiz;
  if ((player1 != nullptr ? player1->guiScreen() : oo::GUIScreenID{}) !=
      oo::GUIScreenID::kMain) {
    // don't draw on text screens
    return;
  }
  GLfloat alpha =
      info.get<oo::NonNegative<float>>(kAlphaKey, 1.0f) * overallAlpha;

  GLfloat mfd_color[4] = {0.0, 1.0, 0.0, static_cast<GLfloat>(0.9 * alpha)};
  std::shared_ptr<oo::Color> mfdcol =
      oo::Color::colorWithDescription(PListForKeyIn(info, COLOR_KEY));
  if (mfdcol != nullptr) {
    mfdcol->getRed(&mfd_color[0], &mfd_color[1], &mfd_color[2], &mfd_color[3]);
  }
  if (index != (player1 != nullptr ? player1->getActiveMFD() : 0)) {
    mfd_color[3] *= static_cast<GLfloat>(0.75);
  }
  drawSurroundInternal(info, mfd_color);

  GetCurrentCachedInfo(&cached);
  x = static_cast<std::ptrdiff_t>(
      cached.x + (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                      ? UNIVERSE->getGameView()->getX_offset()
                      : 0.0f) *
                     cached.x0);
  y = static_cast<std::ptrdiff_t>(
      cached.y + (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                      ? UNIVERSE->getGameView()->getY_offset()
                      : 0.0f) *
                     cached.y0);

  siz.width = useDefined(cached.width / 15, MFD_TEXT_WIDTH);
  siz.height = useDefined(cached.height / 10, MFD_TEXT_HEIGHT);

  GLfloat x0 = static_cast<GLfloat>(static_cast<float>(x) - cached.width / 2);
  GLfloat y0 = static_cast<GLfloat>(static_cast<float>(y) + cached.height / 2);
  GLfloat x1 = static_cast<GLfloat>(static_cast<float>(x) + cached.width / 2);
  GLfloat y1 = static_cast<GLfloat>(static_cast<float>(y) - cached.height / 2);
  GLColorWithOverallAlpha(mfd_color, static_cast<GLfloat>(alpha * 0.3));
  OOGLBEGIN(GL_QUADS);
  glVertex3f(x0 - 2, y0 + 2, z1);
  glVertex3f(x0 - 2, y1 - 2, z1);
  glVertex3f(x1 + 2, y1 - 2, z1);
  glVertex3f(x1 + 2, y0 + 2, z1);
  OOGLEND();

  const std::vector<std::string> lines = oo::str::split(text, "\n");
  // text at full opacity
  GLColorWithOverallAlpha(mfd_color, alpha);
  for (i = 0; i < 10; i++) {
    if (static_cast<std::size_t>(i) < lines.size()) {
      const std::string& line = lines[static_cast<std::size_t>(i)];
      y0 -= static_cast<GLfloat>(siz.height);
      // all lines should be shorter than the size of the MFD
      GLfloat textwidth = static_cast<GLfloat>(
          oo::RectFromString(line, 0.0f, 0.0f, siz).size.width);
      if (textwidth <= cached.width) {
        oo::DrawString(line, x0, y0, z1, siz);
      } else {
        // compress it so it fits
        tmpsiz.height = siz.height;
        tmpsiz.width = siz.width * cached.width / textwidth;
        oo::DrawString(line, x0, y0, z1, tmpsiz);
      }
    } else {
      break;
    }
  }
}

//---------------------------------------------------------------------//

void HeadUpDisplay::drawScanner(const oo::PList& info) {
  int i, x, y;
  NSSize siz;
  GLfloat scanner_color[4] = {1.0, 0.0, 0.0, 1.0};

  bool emptyDial = (info.get<float>(kAlphaKey) == 0.0f);

  bool isHostile = false;

  bool inColorBlindMode =
      (UNIVERSE != nullptr ? UNIVERSE->colorblindMode() : 0) != OO_POSTFX_NONE;

  if (emptyDial) {
    // we can skip a lot of code.
    x = y = 0;
    scanner_color[3] = 0.0;      // nothing to see!
    siz = NSMakeSize(1.0, 1.0);  // avoid divide by 0s
  } else {
    struct CachedInfo cached;

    GetCurrentCachedInfo(&cached);

    x = static_cast<int>(
        useDefined(cached.x, SCANNER_CENTRE_X) +
        (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
             ? UNIVERSE->getGameView()->getX_offset()
             : 0.0f) *
            cached.x0);
    y = static_cast<int>(
        useDefined(cached.y, SCANNER_CENTRE_Y) +
        (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
             ? UNIVERSE->getGameView()->getY_offset()
             : 0.0f) *
            cached.y0);
    siz.width = useDefined(cached.width, SCANNER_WIDTH);
    siz.height = useDefined(cached.height, SCANNER_HEIGHT);

    GetRGBAArrayFromInfo(info, scanner_color);

    scanner_color[3] *= overallAlpha;
  }

  GLfloat alpha = scanner_color[3];
  GLfloat col[4] = {1.0, 1.0, 1.0, alpha};  // temporary colour variable

  // approx 1/4
  GLfloat z_factor = static_cast<GLfloat>(siz.height / siz.width);
  GLfloat y_factor = static_cast<GLfloat>(1.0 - sqrt(z_factor));  // approx 1/2

  int scanner_cx = x;
  int scanner_cy = y;

  int scannerFootprint = static_cast<int>(SCANNER_MAX_RANGE * 2.5 / siz.width);

  GLfloat zoom = scanner_zoom;
  if (scanner_ultra_zoom) zoom = static_cast<GLfloat>(pow(2, zoom - 1.0));
  GLfloat max_zoomed_range2 = SCANNER_SCALE * SCANNER_SCALE * 10000.0;
  if (!nonlinear_scanner) {
    max_zoomed_range2 /= zoom * zoom;
  }
  GLfloat max_zoomed_range = sqrt(max_zoomed_range2);

  if (PLAYER == nullptr) return;

  oo::Matrix rotMatrix =
      (PLAYER != nullptr ? PLAYER->rotationMatrix() : oo::Matrix{});
  Vector relativePosition;
  int flash = (static_cast<int>(
                  (UNIVERSE != nullptr ? UNIVERSE->getTime() : 0.0) * 4)) &
              1;

  // use a non-mutable copy so this can't be changed under us.
  int ent_count = static_cast<int>(UNIVERSE->n_entities);
  // grab the public sorted list
  Entity** uni_entities = UNIVERSE->sortedEntities;
  // the C++ entities, their objects retained
  std::vector<Entity*> my_entities(static_cast<std::size_t>(ent_count));
  std::vector<oo::EntityHold> my_holds;  // each one's object, held
  Entity* scannedEntity = nullptr;

  for (i = 0; i < ent_count; i++) {
    // retained
    my_entities[static_cast<std::size_t>(i)] =
        oo::HoldIn(my_holds, uni_entities[i]);
  }

  if (!emptyDial) {
    OOGL(glColor4fv(scanner_color));
    drawScannerGrid(
        static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
        (UNIVERSE != nullptr ? UNIVERSE->getViewDirection() : oo::ViewID{}),
        lineWidth, zoom, nonlinear_scanner, minimalistic_scanner);
  }

  if (checkPlayerInFlight()) {
    GLfloat upscale = static_cast<GLfloat>(zoom * 1.25 / scannerFootprint);
    GLfloat max_blip = 0.0;
    oo::ScanClass drawClass;

    OOVerifyOpenGLState();

    // Debugging code for nonlinear scanner - draws three fake cascade weapons,
    // which looks pretty and enables me to debug the code without the mass
    // slaughter of innocent civillians. if (nonlinear_scanner)
    //{
    //	Vector p = OOVectorMultiplyMatrix(make_vector(10000.0, 0.0, 0.0),
    // rotMatrix); 	GLDrawNonlinearCascadeWeapon( scanner_cx, scanner_cy,
    // z1, siz, p, 5000, zoom, alpha ); 	p =
    // OOVectorMultiplyMatrix(make_vector(10000.0, 4500.0, 0.0), rotMatrix);
    // GLDrawNonlinearCascadeWeapon( scanner_cx, scanner_cy, z1, siz, p, 2000,
    // zoom, alpha ); 	p = OOVectorMultiplyMatrix(make_vector(0.0, 0.0,
    // 20000.0), rotMatrix); 	GLDrawNonlinearCascadeWeapon( scanner_cx,
    // scanner_cy, z1, siz, p, 6000, zoom, alpha );
    //}
    for (i = 0; i < ent_count; i++) {
      // scanner lollypops
      scannedEntity = my_entities[static_cast<std::size_t>(i)];

      drawClass = scannedEntity->getScanClass();

      // cloaked ships - and your own one - don't show up on the scanner.
      if (drawClass == oo::ScanClass::kPlayer ||
          (oo::EntityIsShip(scannedEntity) &&
           (oo::ToShip(scannedEntity) != nullptr
                ? oo::ToShip(scannedEntity)->isCloaked()
                : false))) [[unlikely]] {
        drawClass = oo::ScanClass::kNoDraw;
      }

      if (drawClass != oo::ScanClass::kNoDraw) {
        GLfloat x1, y1, y2;
        float ms_blip = 0.0;

        if (emptyDial) continue;

        if (isnan(scannedEntity->zero_distance)) continue;

        // exit if it's too far away
        GLfloat act_dist = sqrt(scannedEntity->zero_distance);
        GLfloat lim_dist = act_dist - scannedEntity->collision_radius;

        // for efficiency, assume no scannable entity > 10km radius
        if (act_dist > max_zoomed_range + 10000.0) break;

        if (lim_dist > max_zoomed_range) continue;

        // has it sent a recent message
        //
        if (oo::EntityIsShip(scannedEntity))
          ms_blip = static_cast<float>(
              2.0 * (oo::ToShip(scannedEntity) != nullptr
                         ? oo::ToShip(scannedEntity)->getMessageTime()
                         : 0.0));
        if (ms_blip > max_blip) {
          max_blip = ms_blip;
          last_transmitter = scannedEntity->getUniversalID();
        }
        ms_blip -= floor(ms_blip);

        relativePosition =
            (PLAYER != nullptr ? PLAYER->vectorTo(scannedEntity) : Vector{});
        double fuzz = (PLAYER != nullptr ? PLAYER->scannerFuzziness() : 0.0);
        if (fuzz > 0 &&
            !(UNIVERSE != nullptr && UNIVERSE->gameController() != nullptr
                  ? UNIVERSE->gameController()->isGamePaused()
                  : false)) {
          relativePosition =
              vector_add(relativePosition,
                         oo::VectorRandomRadial(static_cast<oo::Scalar>(fuzz)));
        }

        Vector rp = relativePosition;

        if (act_dist > max_zoomed_range)
          scale_vector(&relativePosition, max_zoomed_range / act_dist);

        // rotate the view
        relativePosition =
            oo::VectorMultiplyMatrix(relativePosition, rotMatrix);
        Vector rrp = relativePosition;
        // scale the view
        if (nonlinear_scanner) {
          relativePosition =
              nonlinearScannerScale(relativePosition, zoom, 0.5 * siz.width);
        } else {
          scale_vector(&relativePosition, upscale);
        }

        x1 = relativePosition.x;
        y1 = z_factor * relativePosition.z;
        y2 = y1 + y_factor * relativePosition.y;

        isHostile = false;
        if (oo::EntityIsShip(scannedEntity)) {
          ::ShipEntity* ship = oo::ToShip(scannedEntity);
          isHostile =
              (((ship != nullptr ? ship->hasHostileTarget() : false)) &&
               ((ship != nullptr ? ship->primaryTarget()
                                 : static_cast<Entity*>(nullptr)) == PLAYER));
          GLfloat* base_col =
              (ship != nullptr
                   ? ship->scannerDisplayColorForShip(
                         PLAYER, isHostile, flash,
                         (ship != nullptr ? ship->scannerDisplayColor1()
                                          : static_cast<oo::Color*>(nullptr)),
                         (ship != nullptr ? ship->scannerDisplayColor2()
                                          : static_cast<oo::Color*>(nullptr)),
                         (ship != nullptr ? ship->scannerDisplayColorHostile1()
                                          : static_cast<oo::Color*>(nullptr)),
                         (ship != nullptr ? ship->scannerDisplayColorHostile2()
                                          : static_cast<oo::Color*>(nullptr)))
                   : static_cast<GLfloat*>(nullptr));
          col[0] = base_col[0];
          col[1] = base_col[1];
          col[2] = base_col[2];
          col[3] = alpha * base_col[3];
        } else if (scannedEntity->getIsVisualEffect()) {
          oo::VisualEffectEntity* vis = oo::ToEffect(scannedEntity);
          GLfloat* base_col =
              (vis != nullptr ? vis->scannerDisplayColorForShip(
                                    flash, vis->scannerDisplayColor1(),
                                    vis->scannerDisplayColor2())
                              : static_cast<GLfloat*>(nullptr));
          col[0] = base_col[0];
          col[1] = base_col[1];
          col[2] = base_col[2];
          col[3] = alpha * base_col[3];
        }

        if (scannedEntity->getIsWormhole()) {
          col[0] = blue_color[0];
          col[1] = (flash) ? 1.0 : blue_color[1];
          col[2] = blue_color[2];
          col[3] = alpha * blue_color[3];
        }

        // position the scanner
        x1 += static_cast<GLfloat>(scanner_cx);
        y1 += static_cast<GLfloat>(scanner_cy);
        y2 += static_cast<GLfloat>(scanner_cy);

        if (oo::EntityIsShip(scannedEntity)) {
          ::ShipEntity* ship = oo::ToShip(scannedEntity);
          if ((!nonlinear_scanner && ship->collision_radius * upscale > 4.5) ||
              (nonlinear_scanner &&
               nonlinearScannerFunc(act_dist, zoom,
                                    static_cast<GLfloat>(siz.width)) -
                       nonlinearScannerFunc(lim_dist, zoom,
                                            static_cast<GLfloat>(siz.width)) >
                   4.5)) {
            std::array<Vector, 6> bounds;
            BoundingBox bb = ship->totalBoundingBox;
            bounds[0] = ship->v_forward;
            scale_vector(&bounds[0], bb.max.z);
            bounds[1] = ship->v_forward;
            scale_vector(&bounds[1], bb.min.z);
            bounds[2] = ship->v_right;
            scale_vector(&bounds[2], bb.max.x);
            bounds[3] = ship->v_right;
            scale_vector(&bounds[3], bb.min.x);
            bounds[4] = ship->v_up;
            scale_vector(&bounds[4], bb.max.y);
            bounds[5] = ship->v_up;
            scale_vector(&bounds[5], bb.min.y);
            // rotate the view
            int corner;
            for (corner = 0; corner < 6; corner++) {
              bounds[static_cast<std::size_t>(corner)] =
                  oo::VectorMultiplyMatrix(
                      vector_add(bounds[static_cast<std::size_t>(corner)], rp),
                      rotMatrix);
              if (nonlinear_scanner) {
                bounds[static_cast<std::size_t>(corner)] =
                    nonlinearScannerScale(
                        bounds[static_cast<std::size_t>(corner)], zoom,
                        0.5 * siz.width);
              } else {
                scale_vector(&bounds[static_cast<std::size_t>(corner)],
                             upscale);
              }
              bounds[static_cast<std::size_t>(corner)] = make_vector(
                  bounds[static_cast<std::size_t>(corner)].x +
                      static_cast<oo::Scalar>(scanner_cx),
                  bounds[static_cast<std::size_t>(corner)].z * z_factor +
                      bounds[static_cast<std::size_t>(corner)].y * y_factor +
                      static_cast<GLfloat>(scanner_cy),
                  z1);
            }
            // draw the diamond
            //
            OOGLBEGIN(GL_QUADS);
            glColor4f(col[0], col[1], col[2],
                      static_cast<GLfloat>(0.33333 * col[3]));
            glVertex3f(bounds[0].x, bounds[0].y, bounds[0].z);
            glVertex3f(bounds[4].x, bounds[4].y, bounds[4].z);
            glVertex3f(bounds[1].x, bounds[1].y, bounds[1].z);
            glVertex3f(bounds[5].x, bounds[5].y, bounds[5].z);
            glVertex3f(bounds[2].x, bounds[2].y, bounds[2].z);
            glVertex3f(bounds[4].x, bounds[4].y, bounds[4].z);
            glVertex3f(bounds[3].x, bounds[3].y, bounds[3].z);
            glVertex3f(bounds[5].x, bounds[5].y, bounds[5].z);
            glVertex3f(bounds[2].x, bounds[2].y, bounds[2].z);
            glVertex3f(bounds[0].x, bounds[0].y, bounds[0].z);
            glVertex3f(bounds[3].x, bounds[3].y, bounds[3].z);
            glVertex3f(bounds[1].x, bounds[1].y, bounds[1].z);
            OOGLEND();
          }
        }

        if (ms_blip > 0.0) {
          DrawSpecialOval(
              static_cast<GLfloat>(x1 - 0.5), static_cast<GLfloat>(y2 + 1.5),
              z1, NSMakeSize(16.0 * (1.0 - ms_blip), 8.0 * (1.0 - ms_blip)), 30,
              col);
        }
        if (oo::EntityIsCascadeWeapon(scannedEntity)) {
          if (nonlinear_scanner) {
            GLDrawNonlinearCascadeWeapon(
                static_cast<GLfloat>(scanner_cx),
                static_cast<GLfloat>(scanner_cy), z1, siz, rrp,
                scannedEntity->collision_radius, zoom, alpha);
          } else {
            GLfloat r1 = static_cast<GLfloat>(
                2.5 + scannedEntity->collision_radius * upscale);
            GLfloat l2 = r1 * r1 - relativePosition.y * relativePosition.y;
            GLfloat r0 = (l2 > 0) ? sqrt(l2) : 0;
            if (r0 > 0) {
              OOGL(glColor4f(1.0, 0.5, 1.0, alpha));
              GLDrawOval(static_cast<GLfloat>(x1 - 0.5),
                         static_cast<GLfloat>(y1 + 1.5), z1,
                         NSMakeSize(r0, r0 * siz.height / siz.width), 20);
            }
            OOGL(glColor4f(0.5, 0.0, 1.0,
                           static_cast<GLfloat>(0.33333 * alpha)));
            GLDrawFilledOval(static_cast<GLfloat>(x1 - 0.5),
                             static_cast<GLfloat>(y2 + 1.5), z1,
                             NSMakeSize(r1, r1), 15);
          }
        } else {
#if IDENTIFY_SCANNER_LOLLIPOPS
          if (oo::EntityIsShip(scannedEntity)) {
            glColor4f(1.0, 1.0, 0.5, alpha);
            oo::DrawString([oo::ToShip(scannedEntity) displayName].value_or(""),
                           x1 + 2, y2 + 2, z1, NSMakeSize(8, 8));
          }
#endif
          glColor4fv(col);
          if (inColorBlindMode && isHostile) {
            // in colorblind mode turn hostile blips into X shapes for easier
            // recognition
            OOGLBEGIN(GL_LINES);
            glVertex3f(x1 + 2, y2 + 3, z1);
            glVertex3f(x1 - 3, y2, z1);
            glVertex3f(x1 + 2, y2, z1);
            glVertex3f(x1 - 3, y2 + 3, z1);
            OOGLEND();
          } else {
            OOGLBEGIN(GL_QUADS);
            glVertex3f(x1 - 3, y2, z1);
            glVertex3f(x1 + 2, y2, z1);
            glVertex3f(x1 + 2, y2 + 3, z1);
            glVertex3f(x1 - 3, y2 + 3, z1);
            OOGLEND();
          }
          OOGLBEGIN(GL_QUADS);                     // lollipop tail
          col[3] *= static_cast<GLfloat>(0.3333);  // one third the alpha
          glColor4fv(col);
          glVertex3f(x1, y1, z1);
          glVertex3f(x1 + 2, y1, z1);
          glVertex3f(x1 + 2, y2, z1);
          glVertex3f(x1, y2, z1);
          OOGLEND();
        }
      }
    }
  }

  my_holds.clear();

  OOVerifyOpenGLState();
}

void HeadUpDisplay::drawScannerZoomIndicator(const oo::PList& info) {
  int x, y;
  NSSize siz;
  GLfloat alpha;
  GLfloat zoom_color[4] = {1.0f, 0.1f, 0.0f, 1.0f};
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, ZOOM_INDICATOR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, ZOOM_INDICATOR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, ZOOM_INDICATOR_WIDTH);
  siz.height = useDefined(cached.height, ZOOM_INDICATOR_HEIGHT);

  GetRGBAArrayFromInfo(info, zoom_color);
  zoom_color[3] *= overallAlpha;
  alpha = zoom_color[3];

  GLfloat cx = static_cast<GLfloat>(x - 0.3 * siz.width);
  GLfloat cy = static_cast<GLfloat>(y - 0.75 * siz.height);

  // was zl, which reads as the member z1 (clang-tidy
  // misc-confusable-identifiers)
  int zoomLevel = static_cast<int>(scanner_zoom);
  if (zoomLevel < 1) zoomLevel = 1;
  if (zoomLevel > SCANNER_ZOOM_LEVELS) zoomLevel = SCANNER_ZOOM_LEVELS;
  if (zoomLevel == 1) zoom_color[3] *= static_cast<GLfloat>(0.75);
  if (scanner_ultra_zoom) zoomLevel = static_cast<int>(pow(2, zoomLevel - 1));
  GLColorWithOverallAlpha(zoom_color, alpha);
  OOGL(glEnable(GL_TEXTURE_2D));
  if (FontTexture() != nullptr)
    FontTexture()->apply();  // a message to nil did nothing

  OOGLBEGIN(GL_QUADS);
  if (zoomLevel / 10 > 0)
    drawCharacterQuad(static_cast<uint8_t>(48 + zoomLevel / 10),
                      static_cast<GLfloat>(cx - 0.8 * siz.width), cy, z1, siz);
  drawCharacterQuad(static_cast<uint8_t>(48 + zoomLevel % 10),
                    static_cast<GLfloat>(cx - 0.4 * siz.width), cy, z1, siz);
  drawCharacterQuad(58, cx, cy, z1, siz);
  drawCharacterQuad(49, static_cast<GLfloat>(cx + 0.3 * siz.width), cy, z1,
                    siz);
  OOGLEND();

  oo::Texture::applyNone();
  OOGL(glDisable(GL_TEXTURE_2D));
}

void HeadUpDisplay::drawCompass(const oo::PList& info) {
  int x, y;
  NSSize siz;
  GLfloat alpha;
  GLfloat compass_color[4] = {0.0f, 0.0f, 1.0f, 1.0f};
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, COMPASS_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, COMPASS_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, COMPASS_HALF_SIZE);
  siz.height = useDefined(cached.height, COMPASS_HALF_SIZE);

  GetRGBAArrayFromInfo(info, compass_color);
  compass_color[3] *= overallAlpha;
  alpha = compass_color[3];

  // draw the compass
  oo::Matrix rotMatrix =
      (PLAYER != nullptr ? PLAYER->rotationMatrix() : oo::Matrix{});

  GLfloat h1 = static_cast<GLfloat>(siz.height * 0.125);
  GLfloat h3 = static_cast<GLfloat>(siz.height * 0.375);
  GLfloat w1 = static_cast<GLfloat>(siz.width * 0.125);
  GLfloat w3 = static_cast<GLfloat>(siz.width * 0.375);
  OOGL(GLScaledLineWidth(static_cast<GLfloat>(2.0 * lineWidth)));  // thicker
  OOGL(glColor4f(compass_color[0], compass_color[1], compass_color[2], alpha));
  GLDrawOval(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz, 12);
  OOGL(glColor4f(compass_color[0], compass_color[1], compass_color[2],
                 0.5f * alpha));
  OOGLBEGIN(GL_LINES);
  glVertex3f(static_cast<GLfloat>(x) - w1, static_cast<GLfloat>(y), z1);
  glVertex3f(static_cast<GLfloat>(x) - w3, static_cast<GLfloat>(y), z1);
  glVertex3f(static_cast<GLfloat>(x) + w1, static_cast<GLfloat>(y), z1);
  glVertex3f(static_cast<GLfloat>(x) + w3, static_cast<GLfloat>(y), z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h1, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h3, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) + h1, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) + h3, z1);
  OOGLEND();
  OOGL(GLScaledLineWidth(lineWidth));  // thinner

  if (checkPlayerInSystemFlight() &&
      (PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) !=
          oo::EntityStatus::kLaunching) {
    // normal system
    Entity* reference =
        (PLAYER != nullptr ? PLAYER->getCompassTargetEntity()
                           : static_cast<Entity*>(nullptr));  // the C++ entity

    // translate and rotate the view

    Vector relativePosition =
        (PLAYER != nullptr ? PLAYER->vectorTo(reference) : Vector{});
    relativePosition = oo::VectorMultiplyMatrix(relativePosition, rotMatrix);
    relativePosition =
        vector_normal_or_fallback(relativePosition, kBasisZVector);

    relativePosition.x *= static_cast<oo::Scalar>(siz.width * 0.4);
    relativePosition.y *= static_cast<oo::Scalar>(siz.height * 0.4);
    relativePosition.x += static_cast<oo::Scalar>(x);
    relativePosition.y += static_cast<oo::Scalar>(y);

    siz.width *= 0.2;
    siz.height *= 0.2;
    OOGL(GLScaledLineWidth(static_cast<GLfloat>(2.0 * lineWidth)));
    switch (
        (PLAYER != nullptr ? PLAYER->getCompassMode() : oo::CompassMode{})) {
      case oo::CompassMode::kInactive:
        break;

      case oo::CompassMode::kBasic:
        if (reference != nullptr &&
            reference
                // validateCompassTarget in PlayerEntity.m changes
                // COMPASS_BASIC_MODE target to the main station when inside the
                // planetary aegis or in docking range of the main station
                ->getIsStation())
          drawCompassStationBlipAt(relativePosition, siz, alpha);
        else
          drawCompassPlanetBlipAt(relativePosition, siz, alpha);
        break;

      case oo::CompassMode::kPlanet:
        drawCompassPlanetBlipAt(relativePosition, siz, alpha);
        break;

      case oo::CompassMode::kStation:
        drawCompassStationBlipAt(relativePosition, siz, alpha);
        break;

      case oo::CompassMode::kSun:
        drawCompassSunBlipAt(relativePosition, siz, alpha);
        break;

      case oo::CompassMode::kTarget:
        drawCompassTargetBlipAt(relativePosition, siz, alpha);
        break;

      case oo::CompassMode::kBeacons:
        drawCompassBeaconBlipAt(relativePosition, siz, alpha);
        Entity* beacon = (PLAYER != nullptr ? PLAYER->nextBeacon() : nullptr);
        // nil beacon or drawable: nothing, as the message to nil
        oo::HUDBeaconIcon* beaconIcon = oo::BeaconDrawable(beacon);
        if (beaconIcon != nullptr)
          beaconIcon->drawHUDBeaconIconAt(NSMakePoint(x, y), siz, alpha, z1);
        break;
    }
    OOGL(GLScaledLineWidth(lineWidth));  // reset

    _compassUpdated = true;
    _compassActive = true;
  }
}

void HeadUpDisplay::drawAegis(const oo::PList& /*info*/) {
  // the geometry is the current item's cached
  // info
  if (((UNIVERSE != nullptr ? UNIVERSE->getViewDirection() : oo::ViewID{}) ==
       oo::ViewID::kGUIDisplay) ||
      ((UNIVERSE != nullptr ? UNIVERSE->sun() : nullptr) == nullptr) ||
      ((PLAYER != nullptr ? PLAYER->checkForAegis() : oo::AegisStatus{}) !=
       oo::AegisStatus::kInDockingRange))
    return;  // don't draw

  int x, y;
  NSSize siz;
  GLfloat alpha = 0.5f * overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, AEGIS_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, AEGIS_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, AEGIS_WIDTH);
  siz.height = useDefined(cached.height, AEGIS_HEIGHT);
  alpha *= cached.alpha;

  // draw the aegis indicator
  //
  GLfloat w = static_cast<GLfloat>(siz.width / 16.0);
  GLfloat h = static_cast<GLfloat>(siz.height / 16.0);

  GLfloat strip[] = {-7, 8,  -6, 5,  5,  8,  3,  5,  7, 2,  4,
                     2,  6,  -1, 4,  2,  -4, -1, -6, 2, -4, -1,
                     -7, -1, -3, -4, -5, -7, 6,  -4, 7, -7};

#if 1
  OOGL(glColor4f(0.0f, 1.0f, 0.0f, alpha));
  OOGLBEGIN(GL_QUAD_STRIP);
  int i;
  for (i = 0; i < 32; i += 2) {
    glVertex3f(static_cast<GLfloat>(x) + w * strip[i],
               static_cast<GLfloat>(y) - h * strip[i + 1], z1);
  }
  OOGLEND();
#else
  oo::GLPushModelView();
  oo::GLTranslateModelView(make_vector(x, y, z1));
  oo::GLScaleModelView(make_vector(w, -h, 1.0f));

  OOGL(glColor4f(0.0f, 1.0f, 0.0f, alpha));
  OOGL(glVertexPointer(2, GL_FLOAT, 0, strip));
  OOGL(glEnableClientState(GL_VERTEX_ARRAY));
  OOGL(glDisableClientState(GL_COLOR_ARRAY));

  OOGL(glDrawArrays(GL_QUAD_STRIP, 0, std::size(strip) / 2));
  OOGL(glDisableClientState(GL_VERTEX_ARRAY));

  oo::GLPopModelView();
#endif
}

void HeadUpDisplay::drawTargetReticle(const oo::PList& info) {
  GLfloat alpha =
      info.get<oo::NonNegative<float>>(kAlphaKey, 1.0f) * overallAlpha;

  if ((PLAYER != nullptr ? PLAYER->primaryTarget()
                         : static_cast<Entity*>(nullptr)) != nullptr) {
    hudDrawReticleOnTarget((PLAYER != nullptr ? PLAYER->primaryTarget()
                                              : static_cast<Entity*>(nullptr)),
                           PLAYER, z1, alpha, reticleTargetSensitive,
                           &propertiesReticleTargetSensitive, false, true, info,
                           _reticleColors);
    drawDirectionCue(info);
  }
  // extra feature if extra equipment installed
  if ((PLAYER != nullptr
           ? PLAYER->hasEquipmentItemProviding("EQ_INTEGRATED_TARGETING_SYSTEM")
           : false)) {
    drawSecondaryTargetReticle(info);
  }
}

void HeadUpDisplay::drawSecondaryTargetReticle(const oo::PList& info) {
  GLfloat alpha = static_cast<GLfloat>(
      info.get<oo::NonNegative<float>>(kAlphaKey, 1.0f) * overallAlpha * 0.4);

  ::PlayerEntity* player = PLAYER;
  if ((player != nullptr ? player->hasEquipmentItemProviding("EQ_TARGET_MEMORY")
                         : false)) {
    // needs target memory to be working in addition to any other equipment
    // this item may be bound to
    Entity* primary =
        (player != nullptr ? player->primaryTarget()
                           // the C++ entities: a target may be any entity
                           : static_cast<Entity*>(nullptr));
    for (unsigned i = 0; i < PLAYER_TARGET_MEMORY_SIZE; i++) {
      const std::weak_ptr<Entity> sec_ref =
          (player != nullptr ? player->targetMemory()
                             : std::vector<std::weak_ptr<Entity>>())
              .at(i);  // an empty slot (was OONull) is an empty ref
      // An empty slot is an empty reference; a set one whose entity has gone
      // gives null from oo::LiveEntity below.
      if (!oo::isUnset(sec_ref)) {
        // a weak reference (-isProxy), not an empty slot
        // +0, null once its object has gone
        Entity* secondary = oo::LiveEntity(sec_ref);
        if (secondary != nullptr && secondary != primary) {
          if (secondary->zeroDistance() <= SCANNER_MAX_RANGE2 &&
              secondary->isInSpace()) {
            hudDrawReticleOnTarget(secondary, PLAYER, z1, alpha, false, nullptr,
                                   true, false, info, _reticleColors);
          }
        }
      }
    }
  }
}

void HeadUpDisplay::drawWaypoints(const oo::PList& info) {
  GLfloat alpha =
      info.get<oo::NonNegative<float>>(kAlphaKey, 1.0f) * overallAlpha;
  GLfloat scale = info.get<float>("reticle_scale", ONE_SIXTYFOURTH);

  Entity* compass = (PLAYER != nullptr ? PLAYER->getCompassTargetEntity()
                                       : static_cast<Entity*>(nullptr));

  for (const auto& [waypointKey, waypointRef] :
       (UNIVERSE != nullptr
            ? UNIVERSE->currentWaypoints()
            : std::map<std::string, oo::EntityHold, std::less<>>())) {
    // the universe holds the C++ waypoint
    Entity* waypoint = waypointRef.get();
    hudDrawWaypoint(waypoint, PLAYER, z1, alpha, waypoint == compass, scale);
  }
}

void HeadUpDisplay::drawCustomBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  GLfloat ds = oo::Clamp_0_1_f(
      (PLAYER != nullptr
           ? PLAYER->dialCustomFloat(
                 OptionalStringIn(info, kCustomDialKey).value_or(""))
           : 0.0f));
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, 50);
  siz.height = useDefined(cached.height, 8);
  alpha *= cached.alpha;

  draw_surround = info.get<bool>(kDrawSurroundKey, false);

  SET_COLOR_SURROUND(green_color);
  if (draw_surround) {
    // draw custom surround
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw custom bar
  if (ds > .75) {
    SET_COLOR_HIGH(green_color);
  } else if (ds > .25) {
    SET_COLOR_MEDIUM(yellow_color);
  } else {
    SET_COLOR_LOW(red_color);
  }

  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz, ds);
}

void HeadUpDisplay::drawCustomText(const oo::PList& info) {
  int x, y;
  NSSize size;
  GLfloat alpha = overallAlpha;
  std::string text =
      (PLAYER != nullptr
           ? PLAYER->dialCustomString(
                 OptionalStringIn(info, kCustomDialKey).value_or(""))
           : std::string());  // nil drew nothing, as "" does
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  alpha *= cached.alpha;

  SET_COLOR(yellow_color);

  size.width = useDefined(cached.width, 10.0f);
  size.height = useDefined(cached.height, 10.0f);

  if (info.get<int>("align") == 1) {
    oo::DrawStringAligned(text, static_cast<GLfloat>(x),
                          static_cast<GLfloat>(y), z1, size, true);
  } else {
    oo::DrawStringAligned(text, static_cast<GLfloat>(x),
                          static_cast<GLfloat>(y), z1, size, false);
  }
}

void HeadUpDisplay::drawCustomIndicator(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  GLfloat iv = oo::Clamp_n1_1_f(
      (PLAYER != nullptr
           ? PLAYER->dialCustomFloat(
                 OptionalStringIn(info, kCustomDialKey).value_or(""))
           : 0.0f));

  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, 50);
  siz.height = useDefined(cached.height, 8);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, false);

  if (draw_surround) {
    // draw custom surround
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw custom indicator
  SET_COLOR(yellow_color);
  hudDrawIndicatorAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
                     iv);
}

void HeadUpDisplay::drawCustomLight(const oo::PList& info) {
  int x, y;
  NSSize siz;
  GLfloat alpha = overallAlpha;

  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, 8);
  siz.height = useDefined(cached.height, 8);
  alpha *= cached.alpha;

  GLfloat light_color[4] = {0.25, 0.25, 0.25, 0.0};

  std::shared_ptr<oo::Color> color =
      (PLAYER != nullptr
           ? PLAYER->dialCustomColor(
                 OptionalStringIn(info, kCustomDialKey).value_or(""))
           : std::shared_ptr<oo::Color>());
  if (color != nullptr) {
    // a message to nil left the colour as it was
    color->getRed(&light_color[0], &light_color[1], &light_color[2],
                  &light_color[3]);
  }

  GLColorWithOverallAlpha(light_color, alpha);
  OOGLBEGIN(GL_POLYGON);
  hudDrawStatusIconAt(x, y, static_cast<int>(z1), siz);
  OOGLEND();
  OOGL(glColor4f(0.25, 0.25, 0.25, alpha));
  OOGLBEGIN(GL_LINE_LOOP);
  hudDrawStatusIconAt(x, y, static_cast<int>(z1), siz);
  OOGLEND();
}

void HeadUpDisplay::drawCustomImage(const oo::PList& info) {
  int x, y;
  GLfloat alpha = overallAlpha;

  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, 0) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  alpha *= cached.alpha;

  std::optional<std::string> textureFile = std::optional<std::string>(
      (PLAYER != nullptr
           ? PLAYER->dialCustomString(
                 OptionalStringIn(info, kCustomDialKey).value_or(""))
           : std::string()));
  if (!textureFile.has_value() || textureFile->empty()) {
    return;
  }

  std::shared_ptr<oo::Texture> texture = oo::Texture::textureWithName(
      textureFile, std::string("Images"),
      oo::TextureFlags::kDefaultOptions | oo::TextureFlags::kNoShrink,
      kOOTextureDefaultAnisotropy, kOOTextureDefaultLODBias);
  if (texture == nullptr) {
    OO_LOG_ERR(oo::kLogFileNotFound,
               "HeadUpDisplay couldn't get an image texture name for {}",
               *textureFile);
    return;
  }

  NSSize imageSize = texture->dimensions();
  imageSize.width =
      useDefined(cached.width, static_cast<float>(imageSize.width));
  imageSize.height =
      useDefined(cached.height, static_cast<float>(imageSize.height));

  /* There's possibly some optimisation which could be done by
   * caching the sprite, but regenerating it each frame doesn't
   * appear to take any significant amount of time compared with the
   * time taken to actually render it and the texture will be
   * returned from the cache anyway. - CIM */
  std::shared_ptr<oo::TextureSprite> sprite =
      oo::TextureSprite::initWithTexture(texture.get(), imageSize);

  if (sprite != nullptr)
    sprite->blitCentredToX(static_cast<float>(x), static_cast<float>(y), z1,
                           alpha);  // a message to nil did nothing
}

void HeadUpDisplay::drawSpeedBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  GLfloat ds = (PLAYER != nullptr ? PLAYER->dialSpeed() : 0.0f);
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, SPEED_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, SPEED_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, SPEED_BAR_WIDTH);
  siz.height = useDefined(cached.height, SPEED_BAR_HEIGHT);
  alpha *= cached.alpha;

  draw_surround = info.get<bool>(kDrawSurroundKey, SPEED_BAR_DRAW_SURROUND);

  SET_COLOR_SURROUND(green_color);
  if (draw_surround) {
    // draw speed surround
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw speed bar
  if (ds > .80) {
    SET_COLOR_HIGH(red_color);
  } else if (ds > .25) {
    SET_COLOR_MEDIUM(yellow_color);
  } else {
    SET_COLOR_LOW(green_color);
  }

  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz, ds);
}

void HeadUpDisplay::drawRollBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, ROLL_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, ROLL_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, ROLL_BAR_WIDTH);
  siz.height = useDefined(cached.height, ROLL_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, ROLL_BAR_DRAW_SURROUND);

  if (draw_surround) {
    // draw ROLL surround
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw ROLL bar
  SET_COLOR(yellow_color);
  hudDrawIndicatorAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
                     (PLAYER != nullptr ? PLAYER->dialRoll() : 0.0f));
}

void HeadUpDisplay::drawPitchBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, PITCH_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, PITCH_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, PITCH_BAR_WIDTH);
  siz.height = useDefined(cached.height, PITCH_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, PITCH_BAR_DRAW_SURROUND);

  if (draw_surround) {
    // draw PITCH surround
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw PITCH bar
  SET_COLOR(yellow_color);
  hudDrawIndicatorAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
                     (PLAYER != nullptr ? PLAYER->dialPitch() : 0.0f));
}

void HeadUpDisplay::drawYawBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  // No standard YAW definitions - using PITCH ones instead.
  x = static_cast<int>(
      useDefined(cached.x, PITCH_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, PITCH_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, PITCH_BAR_WIDTH);
  siz.height = useDefined(cached.height, PITCH_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, PITCH_BAR_DRAW_SURROUND);

  if (draw_surround) {
    // draw YAW surround
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw YAW bar
  SET_COLOR(yellow_color);
  hudDrawIndicatorAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
                     (PLAYER != nullptr ? PLAYER->dialYaw() : 0.0f));
}

void HeadUpDisplay::drawEnergyGauge(const oo::PList& info) {
  int x, y;
  unsigned i;
  NSSize siz;
  bool drawSurround, labelled, energyCritical = false;
  GLfloat alpha = overallAlpha;
  GLfloat bankHeight, bankY;
  ::PlayerEntity* player = PLAYER;

  unsigned n_bars = static_cast<unsigned int>(
      (player != nullptr ? player->dialMaxEnergy() : 0.0f) / 64.0);
  n_bars = info.get<unsigned int>(kNBarsKey, n_bars);
  if (n_bars < 1) {
    n_bars = 1;
  }
  GLfloat energy = (player != nullptr ? player->dialEnergy() : 0.0f) *
                   static_cast<float>(n_bars);
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, ENERGY_GAUGE_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, ENERGY_GAUGE_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, ENERGY_GAUGE_WIDTH);
  siz.height = useDefined(cached.height, ENERGY_GAUGE_HEIGHT);
  alpha *= cached.alpha;
  drawSurround = info.get<bool>(kDrawSurroundKey, ENERGY_GAUGE_DRAW_SURROUND);
  labelled = info.get<bool>(kLabelledKey, true);
  if (n_bars > 8) labelled = false;

  if (drawSurround) {
    // draw energy surround
    SET_COLOR_SURROUND(yellow_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }

  bankHeight = static_cast<GLfloat>(siz.height / n_bars);
  // draw energy banks
  // leave a gap between bars
  NSSize barSize = NSMakeSize(siz.width, bankHeight - 2.0);
  GLfloat midBank = bankHeight / 2.0f;
  bankY =
      static_cast<GLfloat>(static_cast<GLfloat>(y) -
                           (static_cast<GLfloat>(n_bars - 1)) * midBank - 1.0);

  // avoid constant colour switching...
  if (labelled) {
    GLColorWithOverallAlpha(green_color, alpha);
    GLfloat labelStartX = static_cast<GLfloat>(x + 0.5f * barSize.width + 3.0f);
    NSSize labelSize = NSMakeSize(9.0, (bankHeight < 18.0) ? bankHeight : 18.0);
    for (i = 0; i < n_bars; i++) {
      oo::DrawString(std::format("E{:x}", n_bars - i), labelStartX,
                     bankY - midBank, z1, labelSize);
      bankY += bankHeight;
    }
  }

  if (energyCritical) {
    SET_COLOR_LOW(red_color);
  } else {
    SET_COLOR_MEDIUM(yellow_color);
  }
  bankY =
      static_cast<GLfloat>(y) - (static_cast<GLfloat>(n_bars - 1)) * midBank;
  for (i = 0; i < n_bars; i++) {
    if (energy > 1.0) {
      hudDrawBarAt(static_cast<GLfloat>(x), bankY, z1, barSize, 1.0);
    } else if (energy > 0.0) {
      hudDrawBarAt(static_cast<GLfloat>(x), bankY, z1, barSize, energy);
    }

    energy -= static_cast<GLfloat>(1.0);
    bankY += bankHeight;
  }
}

void HeadUpDisplay::drawForwardShieldBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  GLfloat shield = (PLAYER != nullptr ? PLAYER->dialForwardShield() : 0.0f);
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, FORWARD_SHIELD_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, FORWARD_SHIELD_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, FORWARD_SHIELD_BAR_WIDTH);
  siz.height = useDefined(cached.height, FORWARD_SHIELD_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround =
      info.get<bool>(kDrawSurroundKey, FORWARD_SHIELD_BAR_DRAW_SURROUND);

  if (draw_surround) {
    // draw forward_shield surround
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw forward_shield bar
  if (shield < .25) {
    SET_COLOR_LOW(red_color);
  } else if (shield < .80) {
    SET_COLOR_MEDIUM(yellow_color);
  } else {
    SET_COLOR_HIGH(green_color);
  }
  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
               shield);
}

void HeadUpDisplay::drawAftShieldBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alpha = overallAlpha;
  GLfloat shield = (PLAYER != nullptr ? PLAYER->dialAftShield() : 0.0f);
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, AFT_SHIELD_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, AFT_SHIELD_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, AFT_SHIELD_BAR_WIDTH);
  siz.height = useDefined(cached.height, AFT_SHIELD_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround =
      info.get<bool>(kDrawSurroundKey, AFT_SHIELD_BAR_DRAW_SURROUND);

  if (draw_surround) {
    // draw forward_shield surround
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }
  // draw forward_shield bar
  if (shield < .25) {
    SET_COLOR_LOW(red_color);
  } else if (shield < .80) {
    SET_COLOR_MEDIUM(yellow_color);
  } else {
    SET_COLOR_HIGH(green_color);
  }
  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
               shield);
}

void HeadUpDisplay::drawFuelBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  float fu, hr;
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, FUEL_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, FUEL_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, FUEL_BAR_WIDTH);
  siz.height = useDefined(cached.height, FUEL_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, false);

  if (draw_surround) {
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }

  fu = (PLAYER != nullptr ? PLAYER->dialFuel() : 0.0f);
  hr = (PLAYER != nullptr ? PLAYER->dialHyperRange() : 0.0f);

  // draw fuel bar
  SET_COLOR_MEDIUM(yellow_color);
  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz, fu);

  // draw range indicator
  if (hr > 0.0f && hr <= 1.0f) {
    if ((PLAYER != nullptr ? PLAYER->hasSufficientFuelForJump() : false)) {
      SET_COLOR_HIGH(green_color);
    } else {
      SET_COLOR_LOW(red_color);
    }
    hudDrawMarkerAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz,
                    hr);
  }
}

void HeadUpDisplay::drawWitchspaceDestination(const oo::PList& info) {
  // A zero-distance jump counts as 0.1LY
  if ((PLAYER != nullptr ? PLAYER->dialHyperRange() : 0.0f) == 0.0f) {
    return;
  }

  int x, y;
  NSSize siz;
  GLfloat alpha = overallAlpha;

  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, WITCHDEST_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, WITCHDEST_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, WITCHDEST_WIDTH);
  siz.height = useDefined(cached.height, WITCHDEST_HEIGHT);
  alpha *= cached.alpha;
  std::string dest =
      (UNIVERSE != nullptr
           ? UNIVERSE->getSystemName(
                 (PLAYER != nullptr ? PLAYER->targetSystemID() : 0))
           : std::optional<std::string>())
          .value_or("");  // nil drew nothing, as "" does
  std::ptrdiff_t concealment =
      ((UNIVERSE != nullptr ? UNIVERSE->getSystemManager() : nullptr) != nullptr
           ? UNIVERSE->getSystemManager()->getPropertiesForSystem(
                 (PLAYER != nullptr ? PLAYER->targetSystemID() : 0),
                 (PLAYER != nullptr ? PLAYER->galaxyNumber() : oo::GalaxyID{}))
           : oo::PList())
          .get<int>("concealment", OO_SYSTEMCONCEALMENT_NONE);
  if (concealment >= OO_SYSTEMCONCEALMENT_NONAME)
    dest = OO_DESC("status-unknown-system");

  SET_COLOR(green_color);

  if (info.get<int>("align") == 1) {
    oo::DrawStringAligned(dest, static_cast<GLfloat>(x),
                          static_cast<GLfloat>(y), z1, siz, true);
  } else {
    oo::DrawStringAligned(dest, static_cast<GLfloat>(x),
                          static_cast<GLfloat>(y), z1, siz, false);
  }
}

void HeadUpDisplay::drawCabinTempBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat temp = (PLAYER != nullptr ? PLAYER->hullHeatLevel() : 0.0f);
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, CABIN_TEMP_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, CABIN_TEMP_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, CABIN_TEMP_BAR_WIDTH);
  siz.height = useDefined(cached.height, CABIN_TEMP_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, false);

  if (draw_surround) {
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }

  int flash =
      static_cast<int>((UNIVERSE != nullptr ? UNIVERSE->getTime() : 0.0) * 4);
  flash &= 1;
  // what color are we?
  if (temp > .80) {
    if (temp > .90 && flash)
      SET_COLOR_CRITICAL(redplus_color);
    else
      SET_COLOR_HIGH(red_color);
  } else {
    if (temp > .25)
      SET_COLOR_MEDIUM(yellow_color);
    else
      SET_COLOR_LOW(green_color);
  }

  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz, temp);
}

void HeadUpDisplay::drawWeaponTempBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat temp = (PLAYER != nullptr ? PLAYER->laserHeatLevel() : 0.0f);
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, WEAPON_TEMP_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, WEAPON_TEMP_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, WEAPON_TEMP_BAR_WIDTH);
  siz.height = useDefined(cached.height, WEAPON_TEMP_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, false);

  if (draw_surround) {
    SET_COLOR_SURROUND(green_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }

  // draw weapon_temp bar (only need to call GLColor() once!)
  if (temp > .80)
    SET_COLOR_HIGH(red_color);
  else if (temp > .25)
    SET_COLOR_MEDIUM(yellow_color);
  else
    SET_COLOR_LOW(green_color);
  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz, temp);
}

void HeadUpDisplay::drawAltitudeBar(const oo::PList& info) {
  int x, y;
  NSSize siz;
  bool draw_surround;
  GLfloat alt = (PLAYER != nullptr ? PLAYER->dialAltitude() : 0.0f);
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, ALTITUDE_BAR_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, ALTITUDE_BAR_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, ALTITUDE_BAR_WIDTH);
  siz.height = useDefined(cached.height, ALTITUDE_BAR_HEIGHT);
  alpha *= cached.alpha;
  draw_surround = info.get<bool>(kDrawSurroundKey, false);

  if (draw_surround) {
    SET_COLOR_SURROUND(yellow_color);
    hudDrawSurroundAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                      siz);
  }

  int flash =
      static_cast<int>((UNIVERSE != nullptr ? UNIVERSE->getTime() : 0.0) * 4);
  flash &= 1;

  // draw altitude bar (evaluating the least amount of ifs per go)
  if (alt < .25) {
    if (alt < .10 && flash)
      SET_COLOR_CRITICAL(redplus_color);
    else
      SET_COLOR_HIGH(red_color);
  } else {
    if (alt < .75)
      SET_COLOR_MEDIUM(yellow_color);
    else
      SET_COLOR_LOW(green_color);
  }

  hudDrawBarAt(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz, alt);
}

static constexpr const char* kDefaultMissileIconKey =
    "oolite-default-missile-icon";
static constexpr const char* kDefaultMineIconKey = "oolite-default-mine-icon";
static const GLfloat kOutlineWidth = 0.5f;

namespace {

/*	An icon definition from descriptions.plist: the entry if it is an array,
   else a null PList (as oo_arrayForKey: gave nil).
*/
oo::PList MissileIconDefinition(const std::string& key) {
  const oo::PList* iconDef = HeadUpDisplayUniverseDescriptions()->find(key);
  return (iconDef != nullptr && iconDef->isArray()) ? *iconDef : oo::PList();
}

oo::PolygonSprite* IconForMissileRole(const std::string& role) {
  static std::map<std::string, std::shared_ptr<oo::PolygonSprite>, std::less<>>
      sIcons;
  oo::PolygonSprite* result = nullptr;

  auto cached = sIcons.find(role);
  if (cached != sIcons.end()) result = cached->second.get();
  if (result == nullptr) {
    std::string key = role;
    oo::PList iconDef = MissileIconDefinition(key);
    std::shared_ptr<oo::PolygonSprite> made;
    if (!iconDef.isNull())
      made = oo::PolygonSprite::initWithDataArray(iconDef, kOutlineWidth, key);
    if (made == nullptr) {
      // No custom icon or bad data
      /*	Backwards compatibility note:
              The old implementation used suffixes "MISSILE" and "MINE" (without
              the underscore), and didn't draw anything if neither was found. I
              believe any difference in practical behavour due to the change
         here will be positive.
              -- Ahruman 2009-10-09
      */
      if (oo::str::hasSuffix(role, "_MISSILE"))
        key = kDefaultMissileIconKey;
      else
        key = kDefaultMineIconKey;

      iconDef = MissileIconDefinition(key);
      made = oo::PolygonSprite::initWithDataArray(iconDef, kOutlineWidth, key);
    }

    if (made != nullptr) {
      result = made.get();
      sIcons[role] = std::move(made);
    }
  }

  return result;
}

}  // namespace

void HeadUpDisplay::drawIconForMissile(::ShipEntity* missile, bool selected,
                                       oo::MissileStatus status, int x, int y,
                                       GLfloat width, GLfloat height,
                                       GLfloat alpha) {
  oo::PolygonSprite* sprite =
      IconForMissileRole((missile != nullptr ? missile->getPrimaryRole()
                                             : std::optional<std::string>())
                             .value_or(""));

  if (selected) {
    // Draw yellow outline.
    oo::GLPushModelView();
    oo::GLTranslateModelView(make_vector(static_cast<float>(x) - width * 2.0f,
                                         static_cast<float>(y) - height * 2.0f,
                                         z1));
    oo::GLScaleModelView(make_vector(width, height, 1.0f));
    GLColorWithOverallAlpha(yellow_color, alpha);
    if (sprite != nullptr)
      sprite->drawOutline();  // a message to nil did nothing
    oo::GLPopModelView();

    // Draw black backing, so outline colour isn’t blended into missile colour.
    oo::GLPushModelView();
    oo::GLTranslateModelView(make_vector(static_cast<float>(x) - width * 2.0f,
                                         static_cast<float>(y) - height * 2.0f,
                                         z1));
    oo::GLScaleModelView(make_vector(width, height, 1.0f));
    GLColorWithOverallAlpha(black_color, alpha);
    if (sprite != nullptr)
      sprite->drawFilled();  // a message to nil did nothing
    oo::GLPopModelView();

    switch (status) {
      case oo::MissileStatus::kSafe:
        GLColorWithOverallAlpha(green_color, alpha);
        break;
      case oo::MissileStatus::kArmed:
        GLColorWithOverallAlpha(yellow_color, alpha);
        break;
      case oo::MissileStatus::kTargetLocked:
        GLColorWithOverallAlpha(red_color, alpha);
        break;
    }
  } else {
    if ((missile != nullptr ? missile->primaryTarget()
                            : static_cast<Entity*>(nullptr)) == nullptr)
      GLColorWithOverallAlpha(green_color, alpha);
    else
      GLColorWithOverallAlpha(red_color, alpha);
  }

  oo::GLPushModelView();
  oo::GLTranslateModelView(make_vector(static_cast<float>(x) - width * 2.0f,
                                       static_cast<float>(y) - height * 2.0f,
                                       z1));
  oo::GLScaleModelView(make_vector(width, height, 1.0f));
  if (sprite != nullptr) sprite->drawFilled();  // a message to nil did nothing
  oo::GLPopModelView();
}

void HeadUpDisplay::drawIconForEmptyPylonAtX(int x, int y, GLfloat width,
                                             GLfloat height, GLfloat alpha) {
  oo::PolygonSprite* sprite = IconForMissileRole(kDefaultMissileIconKey);

  // Draw gray outline.
  oo::GLPushModelView();
  oo::GLTranslateModelView(make_vector(static_cast<float>(x) - width * 2.0f,
                                       static_cast<float>(y) - height * 2.0f,
                                       z1));
  oo::GLScaleModelView(make_vector(width, height, 1.0f));
  GLColorWithOverallAlpha(lightgray_color, alpha);
  if (sprite != nullptr) sprite->drawOutline();  // a message to nil did nothing
  oo::GLPopModelView();
}

void HeadUpDisplay::drawMissileDisplay(const oo::PList& info) {
  int x, y, sp;
  NSSize siz;
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, MISSILES_DISPLAY_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, MISSILES_DISPLAY_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, MISSILE_ICON_WIDTH);
  siz.height = useDefined(cached.height, MISSILE_ICON_HEIGHT);
  alpha *= cached.alpha;
  sp = static_cast<int>(
      info.get<unsigned int>(kSpacingKey, MISSILES_DISPLAY_SPACING));

  bool weaponsOnline = (PLAYER != nullptr ? PLAYER->weaponsOnline() : false);
  if (!weaponsOnline)
    alpha *= 0.2f;  // darken missile display if weapons are offline

  if (!(PLAYER != nullptr ? PLAYER->dialIdentEngaged() : false)) {
    oo::MissileStatus status =
        (PLAYER != nullptr ? PLAYER->dialMissileStatus() : oo::MissileStatus{});
    std::size_t i, n_mis = (PLAYER != nullptr ? PLAYER->dialMaxMissiles() : 0);
    for (i = 0; i < n_mis; i++) {
      ::ShipEntity* missile =
          (PLAYER != nullptr ? PLAYER->missileForPylon(i)
                             : static_cast<::ShipEntity*>(nullptr));
      if (missile) {
        drawIconForMissile(
            missile,
            weaponsOnline &&
                i == (PLAYER != nullptr ? PLAYER->getActiveMissile() : 0),
            status, x + static_cast<int>(i) * sp + 2, y,
            static_cast<GLfloat>(siz.width * 0.25f),
            static_cast<GLfloat>(siz.height * 0.25f), alpha);
      } else {
        drawIconForEmptyPylonAtX(x + static_cast<int>(i) * sp + 2, y,
                                 static_cast<GLfloat>(siz.width * 0.25f),
                                 static_cast<GLfloat>(siz.height * 0.25f),
                                 alpha);
      }
    }
  } else {
    x = static_cast<int>(x - (siz.width));
    y = static_cast<int>(y - (siz.height * 0.75));
    siz.width *= 0.80;
    sp = static_cast<int>(sp * (0.75));
    switch ((PLAYER != nullptr ? PLAYER->dialMissileStatus()
                               : oo::MissileStatus{})) {
      case oo::MissileStatus::kSafe:
        GLColorWithOverallAlpha(green_color, alpha);
        break;
      case oo::MissileStatus::kArmed:
        GLColorWithOverallAlpha(yellow_color, alpha);
        break;
      case oo::MissileStatus::kTargetLocked:
        GLColorWithOverallAlpha(red_color, alpha);
        break;
    }
    OOGLBEGIN(GL_QUADS);
    glVertex3i(x, y, static_cast<GLint>(z1));
    glVertex3i(static_cast<GLint>(x + siz.width), y, static_cast<GLint>(z1));
    glVertex3i(static_cast<GLint>(x + siz.width),
               static_cast<GLint>(y + siz.height), static_cast<GLint>(z1));
    glVertex3i(x, static_cast<GLint>(y + siz.height), static_cast<GLint>(z1));
    OOGLEND();
    GLColorWithOverallAlpha(green_color, alpha);
    oo::DrawString((PLAYER != nullptr ? PLAYER->dialTargetName()
                                      : std::optional<std::string>())
                       .value_or(""),
                   static_cast<GLfloat>(x + sp), static_cast<GLfloat>(y - 1),
                   z1, NSMakeSize(siz.width, siz.height));
  }
}

void HeadUpDisplay::drawStatusLight(const oo::PList& /*info*/) {
  int x, y;
  NSSize siz;
  GLfloat alpha = overallAlpha;
  bool blueAlert = cloakIndicatorOnStatusLight &&
                   (PLAYER != nullptr ? PLAYER->isCloaked() : false);
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, STATUS_LIGHT_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, STATUS_LIGHT_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, STATUS_LIGHT_HEIGHT);
  siz.height = useDefined(cached.height, STATUS_LIGHT_HEIGHT);
  alpha *= cached.alpha;

  GLfloat status_color[4] = {0.25, 0.25, 0.25, 1.0};
  oo::AlertCondition alertCondition =
      (PLAYER != nullptr ? PLAYER->getAlertCondition() : oo::AlertCondition{});
  GLfloat flash_alpha = static_cast<GLfloat>(
      0.333 *
      (2.0f +
       sin(static_cast<GLfloat>(UNIVERSE != nullptr ? UNIVERSE->getTime()
                                                    : 0.0) *
           2.5f * static_cast<float>(oo::ToUnderlying(alertCondition)))));

  switch (alertCondition) {
    case oo::AlertCondition::kRed:
      status_color[0] = red_color[0];
      status_color[1] = red_color[1];
      status_color[2] = blueAlert ? blue_color[2] : red_color[2];
      break;

    case oo::AlertCondition::kGreen:
      status_color[0] = green_color[0];
      status_color[1] = green_color[1];
      status_color[2] = blueAlert ? blue_color[2] : green_color[2];
      break;

    case oo::AlertCondition::kYellow:
      status_color[0] = yellow_color[0];
      status_color[1] = yellow_color[1];
      status_color[2] = blueAlert ? blue_color[2] : yellow_color[2];
      break;

    default:
    case oo::AlertCondition::kDocked:
      break;
  }
  status_color[3] = flash_alpha;
  GLColorWithOverallAlpha(status_color, alpha);
  OOGLBEGIN(GL_POLYGON);
  hudDrawStatusIconAt(x, y, static_cast<int>(z1), siz);
  OOGLEND();
  OOGL(glColor4f(0.25, 0.25, 0.25, alpha));
  OOGLBEGIN(GL_LINE_LOOP);
  hudDrawStatusIconAt(x, y, static_cast<int>(z1), siz);
  OOGLEND();
}

void HeadUpDisplay::drawDirectionCue(const oo::PList& /*info*/) {
  GLfloat alpha = overallAlpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  alpha *= cached.alpha;

  if ((UNIVERSE != nullptr ? UNIVERSE->getDisplayGUI() : false)) return;

  Entity* target =
      (PLAYER != nullptr ? PLAYER->primaryTarget()
                         : static_cast<Entity*>(nullptr));  // the C++ entity
  if (target == nullptr) return;

  // draw the direction cue
  oo::Matrix rotMatrix;

  rotMatrix = (PLAYER != nullptr ? PLAYER->rotationMatrix() : oo::Matrix{});

  if ((UNIVERSE != nullptr ? UNIVERSE->getViewDirection() : oo::ViewID{}) !=
      oo::ViewID::kGUIDisplay) {
    const GLfloat innerSize = CROSSHAIR_SIZE;
    const GLfloat width = CROSSHAIR_SIZE * ONE_EIGHTH;
    const GLfloat outerSize = CROSSHAIR_SIZE * (1.0f + ONE_EIGHTH + ONE_EIGHTH);
    const float visMin = 0.994521895368273f;  // cos(6 degrees)
    const float visMax = 0.984807753012208f;  // cos(10 degrees)

    // Transform the view
    Vector rpn = (PLAYER != nullptr ? PLAYER->vectorTo(target) : Vector{});
    rpn = oo::VectorMultiplyMatrix(rpn, rotMatrix);
    Vector drawPos = rpn;
    Vector forward = kZeroVector;

    switch (
        (UNIVERSE != nullptr ? UNIVERSE->getViewDirection() : oo::ViewID{})) {
      case oo::ViewID::kForward:
        forward = kBasisZVector;
        break;
      case oo::ViewID::kAft:
        drawPos.x = -drawPos.x;
        forward = vector_flip(kBasisZVector);
        break;
      case oo::ViewID::kPort:
        drawPos.x = drawPos.z;
        forward = vector_flip(kBasisXVector);
        break;
      case oo::ViewID::kStarboard:
        drawPos.x = -drawPos.z;
        forward = kBasisXVector;
        break;
      case oo::ViewID::kCustom:
        return;

      default:
        break;
    }

    float cosAngle = dot_product(vector_normal(rpn), forward);
    float visibility =
        1.0f - ((visMax - cosAngle) * (1.0f / (visMax - visMin)));
    alpha *= oo::Clamp_0_1_f(visibility);

    if (alpha > 0.0f) {
      std::size_t cueColorIndex = target->getIsWormhole()
                                      ? OO_RETICLE_COLOR_WORMHOLE
                                      : OO_RETICLE_COLOR_TARGET;
      // never null: it raises past the end
      oo::Color* directionCueColor =
          ReticleColorAt(_reticleColors, cueColorIndex);
      GLfloat clearColorArray[4] = {directionCueColor->redComponent(),
                                    directionCueColor->greenComponent(),
                                    directionCueColor->blueComponent(), 0.0f};
      GLfloat directionCueColorArray[4] = {directionCueColor->redComponent(),
                                           directionCueColor->greenComponent(),
                                           directionCueColor->blueComponent(),
                                           directionCueColor->alphaComponent()};
      drawPos.z = 0.0f;  // flatten vector
      drawPos = vector_normal(drawPos);
      OOGLBEGIN(GL_LINE_STRIP);
      glColor4fv(clearColorArray);
      glVertex3f(drawPos.x * innerSize - drawPos.y * width,
                 drawPos.y * innerSize + drawPos.x * width, z1);
      GLColorWithOverallAlpha(directionCueColorArray, alpha);
      glVertex3f(drawPos.x * outerSize, drawPos.y * outerSize, z1);
      glColor4fv(clearColorArray);
      glVertex3f(drawPos.x * innerSize + drawPos.y * width,
                 drawPos.y * innerSize - drawPos.x * width, z1);
      OOGLEND();
    }
  }
}

void HeadUpDisplay::drawClock(const oo::PList& info) {
  int x, y;
  NSSize siz;
  GLfloat itemColor[4] = {0.0f, 1.0f, 0.0f, 1.0f};
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, CLOCK_DISPLAY_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, CLOCK_DISPLAY_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, CLOCK_DISPLAY_WIDTH);
  siz.height = useDefined(cached.height, CLOCK_DISPLAY_HEIGHT);

  GetRGBAArrayFromInfo(info, itemColor);
  itemColor[3] *= overallAlpha;

  OOGL(glColor4f(itemColor[0], itemColor[1], itemColor[2], itemColor[3]));
  oo::DrawString((PLAYER != nullptr ? PLAYER->dial_clock() : std::string()),
                 static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz);
}

void HeadUpDisplay::drawPrimedEquipment(const oo::PList& info) {
  if ((PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) ==
      oo::EntityStatus::kDocked) {
    // Can't activate equipment while docked
    return;
  }

  GLfloat itemColor[4] = {0.0f, 1.0f, 0.0f, 1.0f};
  struct CachedInfo cached;

  std::size_t lines = static_cast<std::size_t>(info.get<int>("n_bars", 1));
  std::ptrdiff_t pec = static_cast<std::ptrdiff_t>(
      PLAYER != nullptr ? PLAYER->primedEquipmentCount() : 0);

  GetCurrentCachedInfo(&cached);

  std::ptrdiff_t x = static_cast<std::ptrdiff_t>(
      useDefined(cached.x, PRIMED_DISPLAY_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  std::ptrdiff_t y = static_cast<std::ptrdiff_t>(
      useDefined(cached.y, PRIMED_DISPLAY_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);

  NSSize size = {.width = useDefined(cached.width, PRIMED_DISPLAY_WIDTH),
                 .height = useDefined(cached.height, PRIMED_DISPLAY_HEIGHT)};

  if (pec == 0) {
    // Don't display if no primed equipment fitted
    return;
  }

  GetRGBAArrayFromInfo(info, itemColor);
  itemColor[3] *= overallAlpha;

  if (lines == 1) {
    OOGL(glColor4f(itemColor[0], itemColor[1], itemColor[2], itemColor[3]));
    const std::optional<std::string> equipmentName =
        (PLAYER != nullptr ? PLAYER->primedEquipmentName(0)
                           : std::optional<std::string>());
    oo::DrawString(OOExpandKey("equipment-primed-hud", equipmentName)
                       .value_or(std::string()),
                   static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, size);
  } else {
    std::ptrdiff_t negative = (lines - 1) / 2;
    std::ptrdiff_t positive = lines / 2;
    for (std::ptrdiff_t i = -negative; i <= positive; i++) {
      if (i >= -(pec) / 2 && i <= (pec + 1) / 2) {
        // don't display loops if we have more equipment than lines
        // instead compact the display towards its centre
        GLfloat alphaScale = static_cast<GLfloat>(
            1.0 / ((i < 0) ? (1.0 - static_cast<double>(i))
                           : (1.0 + static_cast<double>(i))));
        OOGL(glColor4f(itemColor[0], itemColor[1], itemColor[2],
                       itemColor[3] * alphaScale));
        oo::DrawString((PLAYER != nullptr ? PLAYER->primedEquipmentName(i)
                                          : std::optional<std::string>())
                           .value_or(""),
                       static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                       size);
      }
      y = static_cast<std::ptrdiff_t>(static_cast<double>(y) - (size.height));
    }
  }
}

void HeadUpDisplay::drawASCTarget(const oo::PList& info) {
  if (!(checkPlayerInSystemFlight() &&
        (PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) !=
            oo::EntityStatus::kLaunching)) {
    // normal system
    // Can't have compass target when docked, etc. (matches blip condition)
    return;
  }

  GLfloat itemColor[4] = {0.0f, 0.0f, 1.0f, 1.0f};
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  std::ptrdiff_t x = static_cast<std::ptrdiff_t>(
      useDefined(cached.x, ASCTARGET_DISPLAY_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  std::ptrdiff_t y = static_cast<std::ptrdiff_t>(
      useDefined(cached.y, ASCTARGET_DISPLAY_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);

  NSSize size = {.width = useDefined(cached.width, ASCTARGET_DISPLAY_WIDTH),
                 .height = useDefined(cached.height, ASCTARGET_DISPLAY_HEIGHT)};

  GetRGBAArrayFromInfo(info, itemColor);
  itemColor[3] *= overallAlpha;

  OOGL(glColor4f(itemColor[0], itemColor[1], itemColor[2], itemColor[3]));
  if (info.get<int>("align") == 1) {
    oo::DrawStringAligned((PLAYER != nullptr ? PLAYER->compassTargetLabel()
                                             : std::optional<std::string>())
                              .value_or(""),
                          static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                          size, true);
  } else {
    oo::DrawStringAligned((PLAYER != nullptr ? PLAYER->compassTargetLabel()
                                             : std::optional<std::string>())
                              .value_or(""),
                          static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1,
                          size, false);
  }
}

void HeadUpDisplay::drawWeaponsOfflineText(const oo::PList& info) {
  oo::ViewID viewID =
      (UNIVERSE != nullptr ? UNIVERSE->getViewDirection() : oo::ViewID{});
  GLfloat textColor[4] = {0.0f, 1.0f, 0.0f, 1.0f};

  if (viewID == oo::ViewID::kCustom || overallAlpha == 0.0f ||
      !((PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) ==
            oo::EntityStatus::kInFlight ||
        (PLAYER != nullptr ? PLAYER->status() : oo::EntityStatus{}) ==
            oo::EntityStatus::kWitchspaceCountdown) ||
      (UNIVERSE != nullptr ? UNIVERSE->getDisplayGUI() : false)) {
    // Don't draw weapons offline text
    return;
  }

  if (!(PLAYER != nullptr ? PLAYER->weaponsOnline() : false)) {
    int x, y;
    NSSize siz;
    struct CachedInfo cached;

    GetCurrentCachedInfo(&cached);

    x = static_cast<int>(
        useDefined(cached.x, WEAPONSOFFLINETEXT_DISPLAY_X) +
        (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
             ? UNIVERSE->getGameView()->getX_offset()
             : 0.0f) *
            cached.x0);
    y = static_cast<int>(
        useDefined(cached.y, WEAPONSOFFLINETEXT_DISPLAY_Y) +
        (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
             ? UNIVERSE->getGameView()->getY_offset()
             : 0.0f) *
            cached.y0);
    siz.width = useDefined(cached.width, WEAPONSOFFLINETEXT_WIDTH);
    siz.height = useDefined(cached.height, WEAPONSOFFLINETEXT_HEIGHT);

    GetRGBAArrayFromInfo(info, textColor);
    textColor[3] *= overallAlpha;

    OOGL(glColor4f(textColor[0], textColor[1], textColor[2], textColor[3]));
    // TODO: some caching required...
    oo::DrawString(OO_DESC("weapons-systems-offline"), static_cast<GLfloat>(x),
                   static_cast<GLfloat>(y), z1, siz);
  }
}

void HeadUpDisplay::drawFPSInfoCounter(const oo::PList& info) {
  if (!(UNIVERSE != nullptr ? UNIVERSE->getDisplayFPS() : false)) return;

  int x, y;
  NSSize siz;
  struct CachedInfo cached;
  GLfloat textColor[4] = {0.0, 1.0, 0.0, 1.0};

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, FPSINFO_DISPLAY_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, FPSINFO_DISPLAY_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, FPSINFO_DISPLAY_WIDTH);
  siz.height = useDefined(cached.height, FPSINFO_DISPLAY_HEIGHT);

  // We would normally set a variable alpha value here, but in this case we
  // don't. We prefer the FPS counter to be always visible - Nikos 20100405
  GetRGBAArrayFromInfo(info, textColor);
  OOGL(glColor4f(textColor[0], textColor[1], textColor[2], 1.0f));
  oo::DrawString((PLAYER != nullptr ? PLAYER->dial_fpsinfo() : std::string()),
                 static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1, siz);

#ifndef NDEBUG
  NSSize siz08 = NSMakeSize(0.8 * siz.width, 0.8 * siz.width);
  std::string collDebugInfo = std::format(
      "{} - {}", PLAYER != nullptr ? PLAYER->dial_objinfo() : std::string(),
      UNIVERSE != nullptr ? UNIVERSE->collisionDescription() : std::string());
  oo::DrawString(collDebugInfo, static_cast<GLfloat>(x),
                 static_cast<GLfloat>(y - siz.height), z1, siz);

  HPVector playerPos = (PLAYER != nullptr ? PLAYER->getPosition() : HPVector{});
  std::string positionInfo = std::format(
      "abs {:.2f} {:.2f} {:.2f} / {}", playerPos.x, playerPos.y, playerPos.z,
      (UNIVERSE != nullptr ? UNIVERSE->expressPosition(playerPos, "pwm")
                           : std::optional<std::string>())
          .value_or("(null)"));

  oo::DrawString(positionInfo, static_cast<GLfloat>(x),
                 static_cast<GLfloat>(y - 1.8 * siz.height), z1, siz08);

  std::string timeAccelerationFactorInfo = std::format(
      "TAF: {}{:.2f}", OO_DESC("multiplication-sign").c_str(),
      (UNIVERSE != nullptr ? UNIVERSE->getTimeAccelerationFactor() : 0.0));
  oo::DrawString(timeAccelerationFactorInfo, static_cast<GLfloat>(x),
                 static_cast<GLfloat>(y - 3.2 * siz08.height), z1, siz08);
#endif
}

void HeadUpDisplay::drawScoopStatus(const oo::PList& info) {
  int i, x, y;
  NSSize siz;
  GLfloat alpha;
  struct CachedInfo cached;

  GetCurrentCachedInfo(&cached);

  x = static_cast<int>(
      useDefined(cached.x, SCOOPSTATUS_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0);
  y = static_cast<int>(
      useDefined(cached.y, SCOOPSTATUS_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0);
  siz.width = useDefined(cached.width, SCOOPSTATUS_WIDTH);
  siz.height = useDefined(cached.height, SCOOPSTATUS_HEIGHT);
  // default alpha value different from all others, won't use cached.alpha
  alpha = info.get<oo::NonNegative<float>>(kAlphaKey, 0.75f);

  const GLfloat* s0_color = red_color;
  GLfloat s1c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  GLfloat s2c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  GLfloat s3c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  oo::FuelScoopStatus scoop_status =
      (PLAYER != nullptr ? PLAYER->dialFuelScoopStatus()
                         : oo::FuelScoopStatus{});
  GLfloat t =
      (UNIVERSE != nullptr ? static_cast<GLfloat>(UNIVERSE->getTime()) : 0.0);
  GLfloat a1 = alpha * 0.5f * (1.0f + sin(t * 8.0f));
  GLfloat a2 = alpha * 0.5f * (1.0f + sin(t * 8.0f - 1.0f));
  GLfloat a3 = alpha * 0.5f * (1.0f + sin(t * 8.0f - 2.0f));

  switch (scoop_status) {
    case oo::FuelScoopStatus::kNotInstalled:
      return;  // don't draw

    case oo::FuelScoopStatus::kFullHold:
      s0_color = darkgreen_color;
      alpha *= static_cast<GLfloat>(0.75);
      break;

    case oo::FuelScoopStatus::kActive:
    case oo::FuelScoopStatus::kOkay:
      s0_color = green_color;
      break;
  }

  for (i = 0; i < 3; i++) {
    s1c[i] = s0_color[i];
    s2c[i] = s0_color[i];
    s3c[i] = s0_color[i];
  }
  if (scoop_status == oo::FuelScoopStatus::kFullHold) {
    s3c[0] = red_color[0];
    s3c[1] = red_color[1];
    s3c[2] = red_color[2];
  }
  if (scoop_status == oo::FuelScoopStatus::kActive) {
    s1c[3] = alpha * a1;
    s2c[3] = alpha * a2;
    s3c[3] = alpha * a3;
  } else {
    s1c[3] = alpha;
    s2c[3] = alpha;
    s3c[3] = alpha;
  }

  GLfloat w1 = static_cast<GLfloat>(siz.width / 8.0);
  GLfloat w2 = static_cast<GLfloat>(2.0 * w1);
  //	GLfloat w3 = 3.0 * w1;
  GLfloat w4 = static_cast<GLfloat>(4.0 * w1);
  GLfloat h1 = static_cast<GLfloat>(siz.height / 8.0);
  GLfloat h2 = static_cast<GLfloat>(2.0 * h1);
  GLfloat h3 = static_cast<GLfloat>(3.0 * h1);
  GLfloat h4 = static_cast<GLfloat>(4.0 * h1);

  OOGL(glDisable(GL_TEXTURE_2D));
  OOGLBEGIN(GL_QUADS);
  // section 1
  GLColorWithOverallAlpha(s1c, overallAlpha);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) + h1, z1);
  glVertex3f(static_cast<GLfloat>(x) - w2, static_cast<GLfloat>(y) + h2, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) + h3, z1);
  glVertex3f(static_cast<GLfloat>(x) + w2, static_cast<GLfloat>(y) + h2, z1);
  // section 2
  GLColorWithOverallAlpha(s2c, overallAlpha);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h1, z1);
  glVertex3f(static_cast<GLfloat>(x) - w4, static_cast<GLfloat>(y) + h1, z1);
  glVertex3f(static_cast<GLfloat>(x) - w4, static_cast<GLfloat>(y) + h2, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h1, z1);
  glVertex3f(static_cast<GLfloat>(x) + w4, static_cast<GLfloat>(y) + h1, z1);
  glVertex3f(static_cast<GLfloat>(x) + w4, static_cast<GLfloat>(y) + h2, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y), z1);
  // section 3
  GLColorWithOverallAlpha(s3c, overallAlpha);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h4, z1);
  glVertex3f(static_cast<GLfloat>(x) - w2, static_cast<GLfloat>(y) - h2, z1);
  glVertex3f(static_cast<GLfloat>(x) - w2, static_cast<GLfloat>(y) - h1, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h2, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h4, z1);
  glVertex3f(static_cast<GLfloat>(x) + w2, static_cast<GLfloat>(y) - h2, z1);
  glVertex3f(static_cast<GLfloat>(x) + w2, static_cast<GLfloat>(y) - h1, z1);
  glVertex3f(static_cast<GLfloat>(x), static_cast<GLfloat>(y) - h2, z1);
  OOGLEND();
}

void HeadUpDisplay::drawStickSensitivityIndicator(const oo::PList& /*info*/) {
  GLfloat x, y;
  NSSize siz;
  GLfloat alpha = overallAlpha;
  bool mouse = (PLAYER != nullptr ? PLAYER->isMouseControlOn() : false);
  // made by the platform's registered factory
  oo::JoystickManager* stickHandler = oo::JoystickManager::sharedStickHandler();
  struct CachedInfo cached;

  if (stickHandler == nullptr || !stickHandler->joystickCount()) {
    // a message to nil answered 0
    return;  // no need to draw if no joystick fitted
  }

  GetCurrentCachedInfo(&cached);

  x = useDefined(cached.x, STATUS_LIGHT_CENTRE_X) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getX_offset()
           : 0.0f) *
          cached.x0;
  y = useDefined(cached.y, STATUS_LIGHT_CENTRE_Y) +
      (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
           ? UNIVERSE->getGameView()->getY_offset()
           : 0.0f) *
          cached.y0;
  siz.width = useDefined(cached.width, STATUS_LIGHT_HEIGHT);
  siz.height = useDefined(cached.height, STATUS_LIGHT_HEIGHT);
  alpha *= cached.alpha;

  GLfloat div = static_cast<GLfloat>(stickHandler->getSensitivity());

  GLColorWithOverallAlpha(black_color, alpha / 4);
  GLDrawFilledOval(x, y, z1, siz, 10);

  GLColorWithOverallAlpha((div < 1.0 || mouse) ? lightgray_color : green_color,
                          alpha);
  OOGL(GLScaledLineWidth(_crosshairWidth * lineWidth));

  if (div >= 1.0) {
    if (!mouse) {
      NSSize siz8th = {siz.width / 8, siz.height / 8};
      GLDrawFilledOval(x, y, z1, siz8th, 30);

      if (div == 1.0)  // normal mode
        GLColorWithOverallAlpha(lightgray_color, alpha);
    }

    siz.width -= _crosshairWidth * lineWidth / 2;
    siz.height -= _crosshairWidth * lineWidth / 2;
    GLDrawOval(x, y, z1, siz, 10);
  } else if (div < 1.0) {  // insensitive mode (shouldn't happen)
    GLDrawFilledOval(x, y, z1, siz, 10);
  }

  OOGL(GLScaledLineWidth(lineWidth));  // reset
}

void HeadUpDisplay::drawTrumbles(const oo::PList& /*info*/) {
  PlayerEntity* player = PLAYER;
  std::shared_ptr<oo::Trumble>* trumbles = player->trumbleArray();
  std::size_t i;
  for (i = player->getTrumbleCount(); i > 0; i--) {
    trumbles[i - 1]->drawTrumble(z1);
  }
}

namespace {

void prefetchData(const oo::PList& info, struct CachedInfo* data) {
  data->x = info.get<float>(kXKey, NOT_DEFINED);
  data->x0 = info.get<float>(kXOriginKey, 0.0);
  data->y = info.get<float>(kYKey, NOT_DEFINED);
  data->y0 = info.get<float>(kYOriginKey, 0.0);
  data->width = info.get<float>(kWidthKey, NOT_DEFINED);
  data->height = info.get<float>(kHeightKey, NOT_DEFINED);
  data->alpha = info.get<oo::NonNegative<float>>(kAlphaKey, 1.0f);
}

}  // namespace

inline void SetCompassBlipColor(GLfloat relativeZ, GLfloat alpha) {
  if (relativeZ >= 0.0f) {
    OOGL(glColor4f(0.0f, 1.0f, 0.0f, alpha));
  } else {
    OOGL(glColor4f(1.0f, 0.0f, 0.0f, alpha));
  }
}

void HeadUpDisplay::drawCompassPlanetBlipAt(Vector relativePosition, NSSize siz,
                                            GLfloat alpha) {
  if (relativePosition.z >= 0) {
    OOGL(glColor4f(0.0, 1.0, 0.0, static_cast<GLfloat>(0.75 * alpha)));
    GLDrawFilledOval(relativePosition.x, relativePosition.y, z1, siz, 30);
    OOGL(glColor4f(0.0, 1.0, 0.0, alpha));
    GLDrawOval(relativePosition.x, relativePosition.y, z1, siz, 30);
  } else {
    OOGL(glColor4f(1.0, 0.0, 0.0, alpha));
    GLDrawOval(relativePosition.x, relativePosition.y, z1, siz, 30);
  }
}

void HeadUpDisplay::drawCompassStationBlipAt(Vector relativePosition,
                                             NSSize siz, GLfloat alpha) {
  SetCompassBlipColor(relativePosition.z, alpha);

  OOGLBEGIN(GL_LINE_LOOP);
  glVertex3f(static_cast<GLfloat>(relativePosition.x - 0.5 * siz.width),
             static_cast<GLfloat>(relativePosition.y - 0.5 * siz.height), z1);
  glVertex3f(static_cast<GLfloat>(relativePosition.x + 0.5 * siz.width),
             static_cast<GLfloat>(relativePosition.y - 0.5 * siz.height), z1);
  glVertex3f(static_cast<GLfloat>(relativePosition.x + 0.5 * siz.width),
             static_cast<GLfloat>(relativePosition.y + 0.5 * siz.height), z1);
  glVertex3f(static_cast<GLfloat>(relativePosition.x - 0.5 * siz.width),
             static_cast<GLfloat>(relativePosition.y + 0.5 * siz.height), z1);
  OOGLEND();
}

void HeadUpDisplay::drawCompassSunBlipAt(Vector relativePosition, NSSize siz,
                                         GLfloat alpha) {
  OOGL(glColor4f(1.0, 1.0, 0.0, static_cast<GLfloat>(0.75 * alpha)));
  GLDrawFilledOval(relativePosition.x, relativePosition.y, z1, siz, 30);

  SetCompassBlipColor(relativePosition.z, alpha);

  GLDrawOval(relativePosition.x, relativePosition.y, z1, siz, 30);
}

void HeadUpDisplay::drawCompassTargetBlipAt(Vector relativePosition, NSSize siz,
                                            GLfloat alpha) {
  SetCompassBlipColor(relativePosition.z, alpha);

  OOGLBEGIN(GL_LINES);
  glVertex3f(static_cast<GLfloat>(relativePosition.x - siz.width),
             relativePosition.y, z1);
  glVertex3f(static_cast<GLfloat>(relativePosition.x + siz.width),
             relativePosition.y, z1);
  glVertex3f(relativePosition.x,
             static_cast<GLfloat>(relativePosition.y - siz.height), z1);
  glVertex3f(relativePosition.x,
             static_cast<GLfloat>(relativePosition.y + siz.height), z1);
  OOGLEND();

  GLDrawOval(relativePosition.x, relativePosition.y, z1, siz, 30);
}

void HeadUpDisplay::drawCompassBeaconBlipAt(Vector relativePosition, NSSize siz,
                                            GLfloat alpha) {
  SetCompassBlipColor(relativePosition.z, alpha);

  OOGLBEGIN(GL_LINES);
  /*		glVertex3f(relativePosition.x - 0.5 * siz.width,
     relativePosition.y - 0.5 * siz.height, z1); glVertex3f(relativePosition.x,
     relativePosition.y + 0.5 * siz.height, z1);

          glVertex3f(relativePosition.x + 0.5 * siz.width, relativePosition.y -
     0.5 * siz.height, z1); glVertex3f(relativePosition.x, relativePosition.y +
     0.5 * siz.height, z1);

          glVertex3f(relativePosition.x - 0.5 * siz.width, relativePosition.y -
     0.5 * siz.height, z1); glVertex3f(relativePosition.x + 0.5 * siz.width,
     relativePosition.y - 0.5 * siz.height, z1); */
  glVertex3f(static_cast<GLfloat>(relativePosition.x + 0.6 * siz.width),
             relativePosition.y, z1);
  glVertex3f(relativePosition.x,
             static_cast<GLfloat>(relativePosition.y + 0.6 * siz.height), z1);

  glVertex3f(static_cast<GLfloat>(relativePosition.x - 0.6 * siz.width),
             relativePosition.y, z1);
  glVertex3f(relativePosition.x,
             static_cast<GLfloat>(relativePosition.y + 0.6 * siz.height), z1);

  glVertex3f(static_cast<GLfloat>(relativePosition.x + 0.6 * siz.width),
             relativePosition.y, z1);
  glVertex3f(relativePosition.x,
             static_cast<GLfloat>(relativePosition.y - 0.6 * siz.height), z1);

  glVertex3f(static_cast<GLfloat>(relativePosition.x - 0.6 * siz.width),
             relativePosition.y, z1);
  glVertex3f(relativePosition.x,
             static_cast<GLfloat>(relativePosition.y - 0.6 * siz.height), z1);

  OOGLEND();
}

//---------------------------------------------------------------------//

static void hudDrawIndicatorAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                               GLfloat amount) {
  if (siz.width > siz.height) {
    GLfloat dial_oy = static_cast<GLfloat>(y - siz.height / 2);
    GLfloat position = static_cast<GLfloat>(x + amount * siz.width / 2);
    OOGLBEGIN(GL_QUADS);
    glVertex3f(position, dial_oy, z);
    glVertex3f(position + 2, y, z);
    glVertex3f(position, static_cast<GLfloat>(dial_oy + siz.height), z);
    glVertex3f(position - 2, y, z);
    OOGLEND();
  } else {
    GLfloat dial_ox = static_cast<GLfloat>(x - siz.width / 2);
    GLfloat position = static_cast<GLfloat>(y + amount * siz.height / 2);
    OOGLBEGIN(GL_QUADS);
    glVertex3f(dial_ox, position, z);
    glVertex3f(x, position + 2, z);
    glVertex3f(static_cast<GLfloat>(dial_ox + siz.width), position, z);
    glVertex3f(x, position - 2, z);
    OOGLEND();
  }
}

static void hudDrawMarkerAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                            GLfloat amount) {
  if (siz.width > siz.height) {
    GLfloat dial_oy = static_cast<GLfloat>(y - siz.height / 2);
    GLfloat position =
        static_cast<GLfloat>(x + amount * siz.width - siz.width / 2);
    OOGLBEGIN(GL_QUADS);
    glVertex3f(position + 1, dial_oy + 1, z);
    glVertex3f(position + 1, static_cast<GLfloat>(dial_oy + siz.height - 1), z);
    glVertex3f(position - 1, static_cast<GLfloat>(dial_oy + siz.height - 1), z);
    glVertex3f(position - 1, dial_oy + 1, z);
    OOGLEND();
  } else {
    GLfloat dial_ox = static_cast<GLfloat>(x - siz.width / 2);
    GLfloat position =
        static_cast<GLfloat>(y + amount * siz.height - siz.height / 2);
    OOGLBEGIN(GL_QUADS);
    glVertex3f(dial_ox + 1, position + 1, z);
    glVertex3f(static_cast<GLfloat>(dial_ox + siz.width - 1), position + 1, z);
    glVertex3f(static_cast<GLfloat>(dial_ox + siz.width - 1), position - 1, z);
    glVertex3f(dial_ox + 1, position - 1, z);
    OOGLEND();
  }
}

static void hudDrawBarAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                         GLfloat amount) {
  GLfloat dial_ox = static_cast<GLfloat>(x - siz.width / 2);
  GLfloat dial_oy = static_cast<GLfloat>(y - siz.height / 2);
  if (fabs(siz.width) > fabs(siz.height)) {
    GLfloat position = static_cast<GLfloat>(dial_ox + amount * siz.width);

    OOGLBEGIN(GL_QUADS);
    glVertex3f(dial_ox, dial_oy, z);
    glVertex3f(position, dial_oy, z);
    glVertex3f(position, static_cast<GLfloat>(dial_oy + siz.height), z);
    glVertex3f(dial_ox, static_cast<GLfloat>(dial_oy + siz.height), z);
    OOGLEND();
  } else {
    GLfloat position = static_cast<GLfloat>(dial_oy + amount * siz.height);

    OOGLBEGIN(GL_QUADS);
    glVertex3f(dial_ox, dial_oy, z);
    glVertex3f(dial_ox, position, z);
    glVertex3f(static_cast<GLfloat>(dial_ox + siz.width), position, z);
    glVertex3f(static_cast<GLfloat>(dial_ox + siz.width), dial_oy, z);
    OOGLEND();
  }
}

static void hudDrawSurroundAt(GLfloat x, GLfloat y, GLfloat z, NSSize siz) {
  GLfloat dial_ox = static_cast<GLfloat>(x - siz.width / 2);
  GLfloat dial_oy = static_cast<GLfloat>(y - siz.height / 2);

  OOGLBEGIN(GL_LINE_LOOP);
  glVertex3f(dial_ox - 2, dial_oy - 2, z);
  glVertex3f(static_cast<GLfloat>(dial_ox + siz.width + 2), dial_oy - 2, z);
  glVertex3f(static_cast<GLfloat>(dial_ox + siz.width + 2),
             static_cast<GLfloat>(dial_oy + siz.height + 2), z);
  glVertex3f(dial_ox - 2, static_cast<GLfloat>(dial_oy + siz.height + 2), z);
  OOGLEND();
}

static void hudDrawStatusIconAt(int x, int y, int z, NSSize siz) {
  int ox = static_cast<int>(x - siz.width / 2.0);
  int oy = static_cast<int>(y - siz.height / 2.0);
  int w = static_cast<int>(siz.width / 4.0);
  int h = static_cast<int>(siz.height / 4.0);

  glVertex3i(ox, oy + h, z);
  glVertex3i(ox, oy + 3 * h, z);
  glVertex3i(ox + w, oy + 4 * h, z);
  glVertex3i(ox + 3 * w, oy + 4 * h, z);
  glVertex3i(ox + 4 * w, oy + 3 * h, z);
  glVertex3i(ox + 4 * w, oy + h, z);
  glVertex3i(ox + 3 * w, oy, z);
  glVertex3i(ox + w, oy, z);
}

namespace {

void hudDrawReticleOnTarget(
    Entity* target, PlayerEntity* player1, GLfloat /*z1*/, GLfloat alpha,
    bool reticleTargetSensitive, oo::PList* propertiesReticleTargetSensitive,
    bool colourFromScannerColour, bool showText, const oo::PList& info,
    const std::vector<std::shared_ptr<oo::Color>>& reticleColors) {
  if (target == nullptr || player1 == nullptr) {
    return;
  }
  if (HeadUpDisplayPlayerGuiScreen(player1) != oo::GUIScreenID::kMain) {
    // don't draw on text screens
    return;
  }

  ShipEntity* target_ship = nullptr;
  std::optional<std::string> legal_desc;

  GLfloat scale = info.get<float>("reticle_scale", ONE_SIXTYFOURTH);

  if (HeadUpDisplayEntityIsShip(target)) {
    target_ship = oo::ToShip(target);
    legal_desc = HeadUpDisplayShipScanDescription(target_ship);
  }

  if (HeadUpDisplayShipIsCloaked(target_ship)) return;

  const MarkersInWholeWindow wholeWindow;
  Vector p1;

  // by definition close enough that single precision is fine
  p1 = HPVectorToVector(
      HPvector_subtract(HeadUpDisplayEntityPosition(target),
                        HeadUpDisplayPlayerViewpointPosition(player1)));

  GLfloat rdist = magnitude(p1);
  GLfloat rsize =
      HeadUpDisplayEntityCollisionRadius(target) /
      (2 * (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                ? UNIVERSE->getGameView()->fov(true)
                : 0.0f));  // FIXME integrate 2 into fov to remove magic number

  if (rsize < rdist * scale) rsize = rdist * scale;

  GLfloat rs0 = rsize;
  GLfloat rs2 = static_cast<GLfloat>(rsize * 0.50);

  oo::GLPushModelView();
  hudRotateViewpointForVirtualDepth(player1, p1);

  if (player1->primaryTarget() == target) {
    // Where the marker's origin lands, through the matrices it is drawn with.
    MyOpenGLView* view =
        UNIVERSE != nullptr ? UNIVERSE->getGameView() : nullptr;
    const NSSize size = view != nullptr ? view->backingViewSize() : NSSize{};
    const Vector ndc =
        oo::VectorMultiplyMatrix(kZeroVector, oo::GLGetModelViewProjection());
    sReticleWindow[0] = (ndc.x + 1.0) / 2.0 * size.width;
    sReticleWindow[1] = (1.0 - ndc.y) / 2.0 * size.height;
    sReticleSceneDirection = sLastMarkerSceneDirection;
    sHaveReticle = true;
  }

  // draw the reticle
  float range = sqrt(target->zero_distance) - target->collision_radius;

  int flash = static_cast<int>(HeadUpDisplayUniverseGetTime() * 4);
  flash &= 1;

  // Draw reticle cyan for Wormholes
  if (HeadUpDisplayEntityIsWormhole(target)) {
    oo::Color* wormholeReticleColor = ReticleColorAt(
        reticleColors,
        OO_RETICLE_COLOR_WORMHOLE);  // never null: it raises past the end
    GLfloat wormholeReticleColorArray[4] = {
        wormholeReticleColor->redComponent(),
        wormholeReticleColor->greenComponent(),
        wormholeReticleColor->blueComponent(),
        wormholeReticleColor->alphaComponent()};
    GLColorWithOverallAlpha(wormholeReticleColorArray, alpha);
  } else {
    // Reticle sensitivity accuracy calculation
    bool isTargeted = false;
    GLfloat probabilityAccuracy;

    if (propertiesReticleTargetSensitive != nullptr) {
      // Only if target is within player's weapon range, we mind for reticle
      // accuracy
      if (range < HeadUpDisplayPlayerWeaponRange(player1)) {
        // After MAX_ACCURACY_RANGE km start decreasing high accuracy
        // probability by ACCURACY_PROBABILITY_DECREASE_FACTOR%
        if (range > MAX_ACCURACY_RANGE) {
          // Every one second re-evaluate accuracy
          if (HeadUpDisplayUniverseGetTime() >
              propertiesReticleTargetSensitive->get<double>(
                  "timeLastAccuracyProbabilityCalculation") +
                  1) {
            probabilityAccuracy = 1 - (range - MAX_ACCURACY_RANGE) *
                                          ACCURACY_PROBABILITY_DECREASE_FACTOR;
            // Make sure probability does not go below a minimum
            probabilityAccuracy = probabilityAccuracy < MIN_PROBABILITY_ACCURACY
                                      ? MIN_PROBABILITY_ACCURACY
                                      : probabilityAccuracy;
            (*propertiesReticleTargetSensitive
                  ->getIf<oo::PList::Dict>())["isAccurate"] =
                oo::PList(((randf() < probabilityAccuracy) ? true : false));

            // Store the time the last accuracy probability has been performed
            (*propertiesReticleTargetSensitive->getIf<
                oo::PList::Dict>())["timeLastAccuracyProbabilityCalculation"] =
                oo::PList(static_cast<double>(HeadUpDisplayUniverseGetTime()));
          }
          if (propertiesReticleTargetSensitive->get<bool>("isAccurate")) {
            // high accuracy reticle
            isTargeted =
                (HeadUpDisplayUniverseFirstEntityTargetedByPlayerPrecisely() ==
                 target);
          } else {
            // low accuracy reticle
            isTargeted =
                (HeadUpDisplayUniverseFirstEntityTargetedByPlayer() == target);
          }
        } else {
          // high accuracy reticle
          isTargeted =
              (HeadUpDisplayUniverseFirstEntityTargetedByPlayerPrecisely() ==
               target);
        }
      }
    }

    // If reticle is target sensitive, draw target box in red
    // when target passes through laser hit-point(with decreasing accuracy)
    // and is within hit-range.
    //
    // NOTE: The following condition also considers (indirectly) the player's
    // weapon range.
    //       'isTargeted' is initialised to FALSE. Only if target is within the
    //       player's weapon range, it might change value. Therefore, it is not
    //       necessary to add '&& range < [player1 weaponRange]' to the
    //       following condition.
    if (colourFromScannerColour) {
      if (HeadUpDisplayEntityIsShip(target)) {
        ShipEntity* ship = oo::ToShip(target);
        bool isHostile = HeadUpDisplayShipIsHostileToPlayer(ship);
        GLColorWithOverallAlpha(
            HeadUpDisplayShipScannerDisplayColor(ship, isHostile, flash),
            alpha);
      } else if (HeadUpDisplayEntityIsVisualEffect(target)) {
        oo::VisualEffectEntity* vis = oo::ToEffect(target);
        GLColorWithOverallAlpha(
            HeadUpDisplayVisualEffectScannerDisplayColor(vis, flash), alpha);
      } else {
        GLColorWithOverallAlpha(green_color, alpha);
      }
    } else {
      std::shared_ptr<oo::Color> reticleDisplayColor;
      if (reticleTargetSensitive && isTargeted) {
        reticleDisplayColor = oo::share(
            ReticleColorAt(reticleColors, OO_RETICLE_COLOR_TARGET_SENSITIVE));
        if (!reticleDisplayColor) reticleDisplayColor = oo::Color::redColor();
      } else {
        reticleDisplayColor =
            oo::share(ReticleColorAt(reticleColors, OO_RETICLE_COLOR_TARGET));
        if (!reticleDisplayColor) reticleDisplayColor = oo::Color::greenColor();
      }
      GLfloat reticleDisplayColorArray[4] = {
          reticleDisplayColor->redComponent(),
          reticleDisplayColor->greenComponent(),
          reticleDisplayColor->blueComponent(),
          reticleDisplayColor->alphaComponent()};
      GLColorWithOverallAlpha(reticleDisplayColorArray, alpha);
    }
  }
  OOGLBEGIN(GL_LINES);
  glVertex2f(rs0, rs2);
  glVertex2f(rs0, rs0);
  glVertex2f(rs0, rs0);
  glVertex2f(rs2, rs0);

  glVertex2f(rs0, -rs2);
  glVertex2f(rs0, -rs0);
  glVertex2f(rs0, -rs0);
  glVertex2f(rs2, -rs0);

  glVertex2f(-rs0, rs2);
  glVertex2f(-rs0, rs0);
  glVertex2f(-rs0, rs0);
  glVertex2f(-rs2, rs0);

  glVertex2f(-rs0, -rs2);
  glVertex2f(-rs0, -rs0);
  glVertex2f(-rs0, -rs0);
  glVertex2f(-rs2, -rs0);
  OOGLEND();

  if (showText) {
    // add text for reticle here
    range *= 0.001f;
    if (range < 0.001f)
      range = 0.0f;  // avoids the occasional -0.001 km distance.
    NSSize textsize = NSMakeSize(rdist * scale, rdist * scale);
    float line_height = rdist * scale;
    std::string infoline = std::format("{:0.3f} {}", range, distance_unit);
    if (legal_desc.has_value())
      infoline = std::format("{} ({})", infoline, *legal_desc);
    // no need to set colour here
    oo::DrawString(HeadUpDisplayPlayerDialTargetName(player1).value_or(""), rs0,
                   static_cast<GLfloat>(0.5 * rs2), 0, textsize);
    oo::DrawString(infoline, rs0, static_cast<GLfloat>(0.5 * rs2 - line_height),
                   0, textsize);

    if (HeadUpDisplayEntityIsWormhole(target)) {
      // Note: No break statements in the following switch() since every case
      //       falls through to the next.  Cases arranged in reverse order.
      switch (
          HeadUpDisplayWormholeScanInfo(static_cast<WormholeEntity*>(target))) {
        case WORMHOLE_SCANINFO::kShip:
          // TOOD: Render anything on the HUD for this?
        case WORMHOLE_SCANINFO::kDestination:
          // Rendered above in dialTargetName, so no need to do anything here
          // unless we want a separate line Destination: XXX ?
        case WORMHOLE_SCANINFO::kArrivalTime: {
          // a format read at run time
          // the format first, as Clang evaluates the arguments: a description
          // that is an array draws
          const std::string etaFormat = OO_DESC("wormhole-ETA-@");
          std::string wormholeETA = oo::str::formatRuntime(
              etaFormat,
              {ClockToString(HeadUpDisplayWormholeEstimatedArrivalTime(
                                 static_cast<WormholeEntity*>(target)),
                             false)});
          oo::DrawString(wormholeETA, rs0,
                         static_cast<GLfloat>(0.5 * rs2 - 3 * line_height), 0,
                         textsize);
        }
          [[fallthrough]];
        case WORMHOLE_SCANINFO::kCollapseTime: {
          oo::TimeDelta timeForCollapsing =
              HeadUpDisplayWormholeExpiryTime(
                  static_cast<WormholeEntity*>(target)) -
              HeadUpDisplayPlayerClockTimeAdjusted(player1);
          int minutesToCollapse =
              static_cast<int>(floor(timeForCollapsing / 60.0));
          int secondsToCollapse = static_cast<int>(timeForCollapsing) % 60;

          std::string wormholeExpiringIn =
              oo::str::formatRuntime(OO_DESC("wormhole-collapsing-in-mm:ss"),
                                     {minutesToCollapse, secondsToCollapse});
          oo::DrawString(wormholeExpiringIn, rs0,
                         static_cast<GLfloat>(0.5 * rs2 - 2 * line_height), 0,
                         textsize);
        }
          [[fallthrough]];
        case WORMHOLE_SCANINFO::kScanned:
        case WORMHOLE_SCANINFO::kNone:
          break;
      }
    }
  }

  oo::GLPopModelView();
}

void hudDrawWaypoint(Entity* waypoint, PlayerEntity* player1, GLfloat /*z1*/,
                     GLfloat alpha, bool selected, GLfloat scale) {
  if (HeadUpDisplayPlayerGuiScreen(player1) != oo::GUIScreenID::kMain) {
    // don't draw on text screens
    return;
  }

  const MarkersInWholeWindow wholeWindow;
  Vector p1 = HPVectorToVector(
      HPvector_subtract(HeadUpDisplayEntityPosition(waypoint),
                        HeadUpDisplayPlayerViewpointPosition(player1)));

  oo::GLPushModelView();
  hudRotateViewpointForVirtualDepth(player1, p1);

  // either close enough that single precision is fine or far enough
  // away that precision is irrelevant

  GLfloat rdist = magnitude(p1);
  GLfloat rsize = rdist * scale;

  GLfloat rs0 = rsize;
  GLfloat rs2 = static_cast<GLfloat>(rsize * 0.50);

  if (selected) {
    GLColorWithOverallAlpha(blue_color, alpha);
  } else {
    GLColorWithOverallAlpha(blue_color, static_cast<GLfloat>(alpha * 0.25));
  }

  OOGLBEGIN(GL_LINES);
  glVertex2f(rs0, rs2);
  glVertex2f(rs2, rs2);
  glVertex2f(rs2, rs0);
  glVertex2f(rs2, rs2);

  glVertex2f(-rs0, rs2);
  glVertex2f(-rs2, rs2);
  glVertex2f(-rs2, rs0);
  glVertex2f(-rs2, rs2);

  glVertex2f(-rs0, -rs2);
  glVertex2f(-rs2, -rs2);
  glVertex2f(-rs2, -rs0);
  glVertex2f(-rs2, -rs2);

  glVertex2f(rs0, -rs2);
  glVertex2f(rs2, -rs2);
  glVertex2f(rs2, -rs0);
  glVertex2f(rs2, -rs2);

  //		glVertex2f(0,-rs2);	glVertex2f(0,rs2);
  //		glVertex2f(rs2,0);	glVertex2f(-rs2,0);
  OOGLEND();

  if (selected) {
    GLfloat range =
        static_cast<GLfloat>(HPdistance(HeadUpDisplayEntityPosition(player1),
                                        HeadUpDisplayEntityPosition(waypoint)) *
                             0.001f);
    if (range < 0.001f)
      range = 0.0f;  // avoids the occasional -0.001 km distance.
    NSSize textsize = NSMakeSize(rdist * scale, rdist * scale);
    float line_height = rdist * scale;
    std::string infoline = std::format("{:0.3f} {}", range, distance_unit);
    oo::DrawString(infoline, static_cast<GLfloat>(rs0 * 0.5),
                   -rs2 - line_height, 0, textsize);
  }

  oo::GLPopModelView();
}

}  // namespace

static void hudRotateViewpointForVirtualDepth(PlayerEntity* player1,
                                              Vector p1) {
  Quaternion back_q = HeadUpDisplayEntityOrientation(player1);
  back_q.w = -back_q.w;  // invert
  Vector v1 = vector_up_from_quaternion(back_q);
  NSSize viewSize = (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
                         ? UNIVERSE->getGameView()->getViewSize()
                         : NSSize{});
  float aspect = static_cast<float>(viewSize.width / viewSize.height);

  // The field of view transformation is really a scale operation on the view
  // window. We must unapply it through these transformations for them to be
  // right. We must also take into account the window aspect ratio.
  float ratio =
      2 * (UNIVERSE != nullptr && UNIVERSE->getGameView() != nullptr
               ? UNIVERSE->getGameView()->fov(true)
               : 0.0f);  // FIXME 2 is magic number; fov should integrate it
  if (3.0f * aspect >= 4.0f) {
    oo::GLScaleModelView(make_vector(1 / ratio, 1 / ratio, 1.0f));
  } else {
    oo::GLScaleModelView(make_vector((4.0f / 3.0f) / (aspect * ratio),
                                     (4.0f / 3.0f) / (aspect * ratio), 1.0f));
  }

  // deal with view directions
  Vector view_dir, view_up = kBasisYVector;
  switch (HeadUpDisplayUniverseViewDirection()) {
    default:
    case oo::ViewID::kForward:
      view_dir.x = 0.0;
      view_dir.y = 0.0;
      view_dir.z = 1.0;
      break;

    case oo::ViewID::kAft:
      view_dir.x = 0.0;
      view_dir.y = 0.0;
      view_dir.z = -1.0;
      quaternion_rotate_about_axis(&back_q, v1,
                                   static_cast<oo::Scalar>(std::numbers::pi));
      break;

    case oo::ViewID::kPort:
      view_dir.x = -1.0;
      view_dir.y = 0.0;
      view_dir.z = 0.0;
      quaternion_rotate_about_axis(
          &back_q, v1, static_cast<oo::Scalar>(0.5 * std::numbers::pi));
      break;

    case oo::ViewID::kStarboard:
      view_dir.x = 1.0;
      view_dir.y = 0.0;
      view_dir.z = 0.0;
      quaternion_rotate_about_axis(
          &back_q, v1, static_cast<oo::Scalar>(-0.5 * std::numbers::pi));
      break;

    case oo::ViewID::kCustom:
      view_dir = HeadUpDisplayPlayerCustomViewForwardVector(player1);
      view_up = HeadUpDisplayPlayerCustomViewUpVector(player1);
      back_q = quaternion_multiply(
          HeadUpDisplayPlayerCustomViewQuaternion(player1), back_q);
      break;
  }
  oo::GLLookAt(view_dir, kZeroVector, view_up);

  // rotate the view
  oo::GLMultModelView(HeadUpDisplayPlayerRotationMatrix(player1));
  // translate the view
  oo::GLTranslateModelView(p1);

  // Spec 008 (research R13): the marker's eye-space position, unscaled. GL eye
  // space looks down -z; the geometry's scene space looks down +z.
  const float markerScale =
      3.0f * aspect >= 4.0f ? 1 / ratio : (4.0f / 3.0f) / (aspect * ratio);
  const oo::Matrix placed = oo::GLGetModelView();
  const Vector eye = oo::VectorMultiplyMatrix(kZeroVector, placed);
  const double distance = std::sqrt(
      static_cast<double>(eye.x / markerScale) * (eye.x / markerScale) +
      static_cast<double>(eye.y / markerScale) * (eye.y / markerScale) +
      static_cast<double>(eye.z) * eye.z);
  if (distance > 0) {
    sLastMarkerSceneDirection = {eye.x / markerScale / distance,
                                 eye.y / markerScale / distance,
                                 -eye.z / distance};
  }
  // With the final warp the space view is no longer the flat projection the
  // marker was placed by: move it, at the same depth, to where the warp drew
  // its target, and size it by the local magnification there.
  MyOpenGLView* gameView =
      UNIVERSE != nullptr ? UNIVERSE->getGameView() : nullptr;
  if (gameView != nullptr && UNIVERSE->spaceViewIsWarped() && eye.z < 0 &&
      distance > 0) {
    const oo::DisplayGeometry& geometry = gameView->displayGeometry();
    const std::optional<oo::WindowPoint> at =
        geometry.sceneToWindow(sLastMarkerSceneDirection);
    const NSSize size = gameView->backingViewSize();
    if (at && size.width > 0 && size.height > 0) {
      // MarkersInWholeWindow's frustum: +-0.5 across, +-0.5 * height / width
      // up, at distance 1.
      const double nx = 2.0 * at->x / size.width - 1.0;
      const double ny = 1.0 - 2.0 * at->y / size.height;
      const double depth = -eye.z;
      const Vector moved = make_vector(
          static_cast<float>(0.5 * nx * depth),
          static_cast<float>(0.5 * size.height / size.width * ny * depth),
          eye.z);
      oo::GLLoadModelView(oo::MatrixMultiply(
          placed, oo::MatrixForTranslation(vector_subtract(moved, eye))));
      // A billboard at this depth covers size.width / depth pixels per unit;
      // the warp shows the target at localPixelsPerRadian / distance.
      const double fov = gameView->fov(true);
      const float grow =
          static_cast<float>(geometry.localPixelsPerRadian(*at) * 2.0 * fov *
                             depth / (size.width * distance));
      if (grow > 0) oo::GLScaleModelView(make_vector(grow, grow, grow));
    }
  }

  // rotate to face player1
  oo::GLMultModelView(oo::MatrixForQuaternionRotation(back_q));

  // We come back now to the previous scale.
  oo::GLScaleModelView(make_vector(ratio, ratio, 1.0f));
  // draw the waypoint
}

static void InitTextEngine() {
  oo::PList fontSpec;
  const oo::PList* widths = nullptr;
  std::string texName;
  std::size_t i, count;

  fontSpec = ResourceManager::dictionaryFromFilesNamed(
      "oolite-font.plist", std::string("Config"), false);

  texName = fontSpec.get<std::string>("texture", "oolite-font.png");
  FontTexture() = oo::Texture::textureWithName(
      texName, std::string("Textures"), kFontTextureOptions, 0.0f,
      -0.75f);  // retained, as -retain kept it

  sF6KernGovt = fontSpec.get<float>("f6KernGovernment", 1.0);
  sF6KernTL = fontSpec.get<float>("f6KernTechLevel", 2.0);

  EncodingConverter() = std::make_unique<oo::EncodingConverter>(fontSpec);
  widths = fontSpec.find("widths");  // used only if it is an array, as before
  count = (widths != nullptr && widths->isArray()) ? widths->count() : 0;
  if (count > 256) count = 256;
  for (i = 0; i != count; ++i) {
    sGlyphWidths[i] =
        static_cast<float>(widths->at<float>(i) * GLYPH_SCALE_FACTOR);
  }
}

namespace {

/*	The display-encoded bytes of text (empty where the conversion failed, or
   before the font is loaded: a message to nil).
*/
oo::Data ConvertedString(const std::string& text) {
  if (EncodingConverter() == nullptr) return oo::Data();
  return EncodingConverter()->convertString(text);
}

}  // namespace

namespace oo {

void HUDResetTextEngine() {
  // DESTROY(): cleared before the release
  const std::shared_ptr<oo::Texture> fontTexture = std::move(FontTexture());
  // DESTROY(): cleared before the release
  const std::unique_ptr<EncodingConverter> encodingConverter =
      std::move(::EncodingConverter());
}

}  // namespace oo

static GLfloat drawCharacterQuad(uint8_t chr, GLfloat x, GLfloat y, GLfloat z,
                                 NSSize siz) {
  // 31 (narrow space) and 32 (space) are non-printing characters, so
  // don't print them, just return their width to move the pointer
  if (chr > 32 || chr < 31) {
    GLfloat texture_x = static_cast<GLfloat>(ONE_SIXTEENTH * (chr & 0x0f));
    GLfloat texture_y = static_cast<GLfloat>(ONE_SIXTEENTH * (chr >> 4));
    if (chr > 32)
      // Adjust for baseline offset change in 1.71 (needed to keep accented
      // characters in box)
      y += static_cast<GLfloat>(ONE_EIGHTH * siz.height);

    glTexCoord2f(texture_x, static_cast<GLfloat>(texture_y + ONE_SIXTEENTH));
    glVertex3f(x, y, z);
    glTexCoord2f(static_cast<GLfloat>(texture_x + ONE_SIXTEENTH),
                 static_cast<GLfloat>(texture_y + ONE_SIXTEENTH));
    glVertex3f(static_cast<GLfloat>(x + siz.width), y, z);
    glTexCoord2f(static_cast<GLfloat>(texture_x + ONE_SIXTEENTH), texture_y);
    glVertex3f(static_cast<GLfloat>(x + siz.width),
               static_cast<GLfloat>(y + siz.height), z);
    glTexCoord2f(texture_x, texture_y);
    glVertex3f(x, static_cast<GLfloat>(y + siz.height), z);
  }
  return static_cast<GLfloat>(siz.width * sGlyphWidths[chr]);
}

namespace oo {

NSRect RectFromString(const std::string& text, GLfloat x, GLfloat y,
                      NSSize siz) {
  GLfloat w = 0;
  oo::Data data;
  const uint8_t* bytes = nullptr;
  std::size_t i, length;

  data = ConvertedString(text);
  bytes = static_cast<const uint8_t*>(data.bytes());
  length = data.length();

  for (i = 0; i < length; i++) {
    w += static_cast<GLfloat>(siz.width * sGlyphWidths[bytes[i]]);
  }

  return NSMakeRect(x, y, w, siz.height);
}

double StringWidthInEm(const std::string& text) {
  return RectFromString(text, 0, 0,
                        NSMakeSize(1.0 / (GLYPH_SCALE_FACTOR * 8.0), 1.0))
      .size.width;
}

}  // namespace oo

void drawHighlight(GLfloat x, GLfloat y, GLfloat z, NSSize siz, GLfloat alpha) {
  // Rounded corners, fading 'shadow' version
  OOGL(glColor4f(0.0f, 0.0f, 0.0f, alpha * 0.4f));  // dark translucent shadow

  OOGLBEGIN(GL_POLYGON);
  // thin 'halo' around the 'solid' highlight
  glVertex3f(x + 1.0f, static_cast<GLfloat>(y + siz.height + 2.5f), z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 3.0f),
             static_cast<GLfloat>(y + siz.height + 2.5f), z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 4.5f),
             static_cast<GLfloat>(y + siz.height + 1.0f), z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 4.5f), y + 3.0f, z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 3.0f), y + 1.5f, z);
  glVertex3f(x + 1.0f, y + 1.5f, z);
  glVertex3f(x - 0.5f, y + 3.0f, z);
  glVertex3f(x - 0.5f, static_cast<GLfloat>(y + siz.height + 1.0f), z);
  OOGLEND();

  OOGLBEGIN(GL_POLYGON);
  glVertex3f(x + 1.0f, static_cast<GLfloat>(y + siz.height + 2.0f), z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 3.0f),
             static_cast<GLfloat>(y + siz.height + 2.0f), z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 4.0f),
             static_cast<GLfloat>(y + siz.height + 1.0f), z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 4.0f), y + 3.0f, z);
  glVertex3f(static_cast<GLfloat>(x + siz.width + 3.0f), y + 2.0f, z);
  glVertex3f(x + 1.0f, y + 2.0f, z);
  glVertex3f(x, y + 3.0f, z);
  glVertex3f(x, static_cast<GLfloat>(y + siz.height + 1.0f), z);
  OOGLEND();
}

namespace oo {

void DrawString(const std::string& text, GLfloat x, GLfloat y, GLfloat z,
                NSSize siz) {
  DrawStringAligned(text, x, y, z, siz, false);
}

void DrawStringAligned(const std::string& text, GLfloat x, GLfloat y, GLfloat z,
                       NSSize siz, bool rightAlign) {
  StartDrawingStrings();
  DrawStringQuadsAligned(text, x, y, z, siz, rightAlign);
  StopDrawingStrings();
}

void StartDrawingStrings() {
  OOSetOpenGLState(OpenGLStateID::kOverlay);

  OOGL(glEnable(GL_TEXTURE_2D));
  if (FontTexture() != nullptr)
    FontTexture()->apply();  // a message to nil did nothing
  OOGLBEGIN(GL_QUADS);
}

void DrawStringQuadsAligned(const std::string& text, GLfloat x, GLfloat y,
                            GLfloat z, NSSize siz, bool rightAlign) {
  GLfloat cx = x;
  std::ptrdiff_t i, length;
  oo::Data data;
  const uint8_t* bytes = nullptr;

  data = ConvertedString(text);
  length = static_cast<std::ptrdiff_t>(data.length());
  bytes = static_cast<const uint8_t*>(data.bytes());

  if (rightAlign) [[unlikely]] {
    cx -=
        static_cast<GLfloat>(RectFromString(text, 0.0f, 0.0f, siz).size.width);
  }

  for (i = 0; i < length; i++) {
    cx += drawCharacterQuad(bytes[i], cx, y, z, siz);
  }
}

void StopDrawingStrings() {
  OOGLEND();

  oo::Texture::applyNone();
  OOGL(glDisable(GL_TEXTURE_2D));

  OOVerifyOpenGLState();
}

void DrawHilightedString(const std::string& text, GLfloat x, GLfloat y,
                         GLfloat z, NSSize siz) {
  GLfloat color[4];

  // get the physical dimensions of the string
  NSSize strsize = RectFromString(text, 0.0f, 0.0f, siz).size;
  strsize.width += 0.5f;

  OOSetOpenGLState(OpenGLStateID::kOverlay);

  OOGL(glPushAttrib(GL_CURRENT_BIT));  // save the text colour
  OOGL(glGetFloatv(GL_CURRENT_COLOR,
                   color));  // we need the original colour's alpha.

  drawHighlight(x, y, z, strsize, color[3]);

  OOGL(glPopAttrib());  // restore the colour

  DrawString(text, x, y, z, siz);

  OOVerifyOpenGLState();
}

void DrawPlanetInfo(int gov, int eco, int tec, GLfloat x, GLfloat y, GLfloat z,
                    NSSize siz) {
  GLfloat govcol[] = {0.5,
                      0.0,
                      static_cast<GLfloat>(0.7),
                      static_cast<GLfloat>(0.7),
                      0.5,
                      static_cast<GLfloat>(0.3),
                      0.0,
                      1.0,
                      static_cast<GLfloat>(0.3),
                      1.0,
                      static_cast<GLfloat>(0.8),
                      static_cast<GLfloat>(0.1),
                      1.0,
                      0.0,
                      0.0,
                      static_cast<GLfloat>(0.1),
                      0.5,
                      1.0,
                      static_cast<GLfloat>(0.7),
                      static_cast<GLfloat>(0.7),
                      static_cast<GLfloat>(0.7),
                      static_cast<GLfloat>(0.7),
                      1.0,
                      1.0};

  GLfloat cx = x;
  int tl = tec + 1;
  GLfloat ce1 = 1.0f - 0.125f * static_cast<float>(eco);

  OOSetOpenGLState(OpenGLStateID::kOverlay);

  OOGL(glEnable(GL_TEXTURE_2D));
  if (FontTexture() != nullptr)
    FontTexture()->apply();  // a message to nil did nothing

  OOGLBEGIN(GL_QUADS);
  {
    HeadUpDisplayUniverseGUISetGLColorFromSetting(
        oo::str::format(kGuiChartEconomyUColor, static_cast<size_t>(eco)),
        Color::colorWithRed(ce1, 1.0f, 0.0f, 1.0f).get(), 1.0);

    // see OODrawHilightedPlanetInfo
    cx += drawCharacterQuad(static_cast<uint8_t>(23 - eco), cx, y, z,
                            siz);  // characters 16..23 are economy symbols
    HeadUpDisplayUniverseGUISetGLColorFromSetting(
        oo::str::format(kGuiChartGovernmentUColor, static_cast<size_t>(gov)),
        Color::colorWithRed(govcol[static_cast<std::size_t>(gov) * 3],
                            govcol[1 + (gov * 3)], govcol[2 + (gov * 3)], 1.0f)
            .get(),
        1.0);

    // charcters 0..7 are government symbols
    cx += drawCharacterQuad(static_cast<uint8_t>(gov), cx, y, z, siz) -
          sF6KernGovt;
    HeadUpDisplayUniverseGUISetGLColorFromSetting(
        kGuiChartTechColor, Color::colorWithRed(0.5, 1.0f, 1.0f, 1.0f).get(),
        1.0);

    if (tl > 9) {
      // display TL clamped between 1..16, this must be a '1'!
      cx += drawCharacterQuad(49, cx, y - 2, z, siz) - sF6KernTL;
    }
    cx += drawCharacterQuad(static_cast<uint8_t>(48 + (tl % 10)), cx, y - 2.0f,
                            z, siz);
  }
  OOGLEND();

  (void)cx;  // Suppress "value not used" analyzer issue.

  oo::Texture::applyNone();
  OOGL(glDisable(GL_TEXTURE_2D));

  OOVerifyOpenGLState();
}

void DrawHilightedPlanetInfo(int gov, int eco, int tec, GLfloat x, GLfloat y,
                             GLfloat z, NSSize siz) {
  float color[4];
  int tl = tec + 1;

  NSSize hisize;

  // get the physical dimensions
  hisize.height = siz.height;
  hisize.width = 0.0f;

  // see OODrawPlanetInfo
  hisize.width += siz.width * sGlyphWidths[static_cast<std::size_t>(23 - eco)];
  hisize.width += siz.width * sGlyphWidths[static_cast<std::size_t>(gov)] - 1.0;
  if (tl > 9) hisize.width += siz.width * sGlyphWidths[49] - 2.0;
  hisize.width +=
      siz.width * sGlyphWidths[static_cast<std::size_t>(48 + (tl % 10))];

  OOSetOpenGLState(OpenGLStateID::kOverlay);

  OOGL(glPushAttrib(GL_CURRENT_BIT));  // save the text colour
  OOGL(glGetFloatv(GL_CURRENT_COLOR,
                   color));  // we need the original colour's alpha.

  drawHighlight(x, y - 2.0f, z, hisize, color[3]);

  OOGL(glPopAttrib());  // restore the colour

  DrawPlanetInfo(gov, eco, tec, x, y, z, siz);

  OOVerifyOpenGLState();
}

}  // namespace oo

static void GLDrawNonlinearCascadeWeapon(GLfloat x, GLfloat y, GLfloat z,
                                         NSSize siz, Vector centre,
                                         GLfloat radius, GLfloat zoom,
                                         GLfloat alpha) {
  Vector spacepos, scannerpos;
  GLfloat theta, phi;
  // approx 1/4
  GLfloat z_factor = static_cast<GLfloat>(siz.height / siz.width);
  GLfloat y_factor = static_cast<GLfloat>(1.0 - sqrt(z_factor));  // approx 1/2
  std::array<oo::GLVector, 25> ring;
  int i, j;

  if (radius * radius > centre.y * centre.y) {
    GLfloat r0 = sqrt(radius * radius - centre.y * centre.y);
    OOGL(glColor4f(1.0, 0.5, 1.0, alpha));
    spacepos.y = 0;
    for (i = 0; i < 24; i++) {
      theta = static_cast<GLfloat>(i * 2 * std::numbers::pi / 24);
      spacepos.x = centre.x + r0 * cos(theta);
      spacepos.z = centre.z + r0 * sin(theta);
      scannerpos =
          HeadUpDisplay::nonlinearScannerScale(spacepos, zoom, 0.5 * siz.width);
      ring[static_cast<std::size_t>(i)].x = x + scannerpos.x;
      ring[static_cast<std::size_t>(i)].y =
          y + scannerpos.z * z_factor + scannerpos.y * y_factor;
      ring[static_cast<std::size_t>(i)].z = z;
    }
    spacepos.x = centre.x + r0;
    spacepos.y = 0;
    spacepos.z = centre.z;
    scannerpos =
        HeadUpDisplay::nonlinearScannerScale(spacepos, zoom, 0.5 * siz.width);
    ring[24].x = x + scannerpos.x;
    ring[24].y = y + scannerpos.z * z_factor + scannerpos.y * y_factor;
    ring[24].z = z;
    GLDrawPoints(ring);
  }
  OOGL(glColor4f(0.5, 0.0, 1.0, static_cast<GLfloat>(0.33333 * alpha)));
  // Here, we draw a sphere distorted by the nonlinear function. We draw the
  // sphere as a set of horizontal strips The even indices of strip are the
  // points on the upper edge of the strip, while odd indices are points on the
  // bottom edge.
  std::array<oo::GLVector, 50> strip;
  spacepos.x = centre.x;
  spacepos.y = centre.y + radius;
  spacepos.z = centre.z;
  scannerpos =
      HeadUpDisplay::nonlinearScannerScale(spacepos, zoom, 0.5 * siz.width);
  for (i = 0; i <= 24; i++) {
    strip[static_cast<std::size_t>(2 * i + 1)].x = x + scannerpos.x;
    strip[static_cast<std::size_t>(2 * i + 1)].y =
        y + scannerpos.y * y_factor + scannerpos.z * z_factor;
    strip[static_cast<std::size_t>(2 * i + 1)].z = z;
  }
  for (i = 1; i <= 24; i++) {
    theta = static_cast<GLfloat>(i * std::numbers::pi / 24);
    for (j = 0; j <= 24; j++) {
      phi = static_cast<GLfloat>(j * std::numbers::pi / 12);
      // copy point from bottom edge of previous strip into top edge position
      strip[static_cast<std::size_t>(2 * j)] =
          strip[static_cast<std::size_t>(2 * j + 1)];

      spacepos.x = centre.x + radius * sin(theta) * cos(phi);
      spacepos.y = centre.y + radius * cos(theta);
      spacepos.z = centre.z + radius * sin(theta) * sin(phi);
      scannerpos =
          HeadUpDisplay::nonlinearScannerScale(spacepos, zoom, 0.5 * siz.width);
      strip[static_cast<std::size_t>(2 * j + 1)].x = x + scannerpos.x;
      strip[static_cast<std::size_t>(2 * j + 1)].y =
          y + scannerpos.y * y_factor + scannerpos.z * z_factor;
      strip[static_cast<std::size_t>(2 * j + 1)].z = z;
    }
    GLDrawQuadStrip(strip);
  }
  return;
}

static GLfloat nonlinearScannerFunc(GLfloat distance, GLfloat zoom,
                                    GLfloat scale) {
  GLfloat x = static_cast<GLfloat>(fabs(distance / SCANNER_MAX_RANGE));
  if (x >= 1.0) return scale;
  if (zoom <= 1.0) return scale * x;
  GLfloat c = 1 / (zoom - 1);
  GLfloat b = c * (c + 1);
  GLfloat a = c + 1;
  return scale * (a - b / (x + c));
}

static void drawScannerGrid(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                            oo::ViewID v_dir, GLfloat thickness, GLfloat zoom,
                            bool nonlinear, bool minimalistic) {
  OOSetOpenGLState(oo::OpenGLStateID::kOverlay);

  MyOpenGLView* gameView =
      (UNIVERSE != nullptr ? UNIVERSE->getGameView() : nullptr);

  GLfloat w1, h1;
  GLfloat ww = static_cast<GLfloat>(0.5 * siz.width);
  GLfloat hh = static_cast<GLfloat>(0.5 * siz.height);

  GLfloat km_scan;
  GLfloat hdiv;
  GLfloat wdiv;
  bool drawdiv = false, drawdiv1 = false, drawdiv5 = false;

  int i, ii;

  OOGL(GLScaledLineWidth(static_cast<GLfloat>(2.0 * thickness)));
  GLDrawOval(x, y, z, siz, 4);
  OOGL(GLScaledLineWidth(thickness));  // reset (thickness = lineWidth)

  OOGLBEGIN(GL_LINES);
  if (!minimalistic) {
    glVertex3f(x, y - hh, z);
    glVertex3f(x, y + hh, z);
    glVertex3f(x - ww, y, z);
    glVertex3f(x + ww, y, z);

    if (nonlinear) {
      if (nonlinearScannerFunc(4000.0, zoom, hh) -
              nonlinearScannerFunc(3000.0, zoom, hh) >
          2)
        drawdiv1 = true;
      if (nonlinearScannerFunc(10000.0, zoom, hh) -
              nonlinearScannerFunc(5000.0, zoom, hh) >
          2)
        drawdiv5 = true;
      wdiv = static_cast<GLfloat>(ww / (0.001 * SCANNER_MAX_RANGE));
      for (i = 1; 1000.0 * i < SCANNER_MAX_RANGE; i++) {
        drawdiv = drawdiv1;
        w1 = wdiv;
        if (i % 10 == 0) {
          w1 = wdiv * 4;
          drawdiv = true;
          if (nonlinearScannerFunc(static_cast<GLfloat>((i + 5) * 1000), zoom,
                                   hh) -
                  nonlinearScannerFunc(static_cast<GLfloat>(i * 1000.0), zoom,
                                       hh) >
              2) {
            drawdiv5 = true;
          } else {
            drawdiv5 = false;
          }
        } else if (i % 5 == 0) {
          w1 = wdiv * 2;
          drawdiv = drawdiv5;
          if (nonlinearScannerFunc(static_cast<GLfloat>((i + 1) * 1000), zoom,
                                   hh) -
                  nonlinearScannerFunc(static_cast<GLfloat>(i * 1000.0), zoom,
                                       hh) >
              2) {
            drawdiv1 = true;
          } else {
            drawdiv1 = false;
          }
        }
        if (drawdiv) {
          h1 = nonlinearScannerFunc(static_cast<GLfloat>(i * 1000.0), zoom, hh);
          glVertex3f(x - w1, y + h1, z);
          glVertex3f(x + w1, y + h1, z);
          glVertex3f(x - w1, y - h1, z);
          glVertex3f(x + w1, y - h1, z);
        }
      }
    } else {
      // calculate kilometer divisions
      km_scan = static_cast<GLfloat>(0.001 * SCANNER_MAX_RANGE / zoom);
      hdiv = static_cast<GLfloat>(0.5 * siz.height / km_scan);
      wdiv = static_cast<GLfloat>(0.25 * siz.width / km_scan);
      if (wdiv < 4.0) {
        wdiv *= static_cast<GLfloat>(2.0);
        ii = 5;
      } else {
        ii = 1;
      }

      for (i = ii; 2.0 * hdiv * i < siz.height; i += ii) {
        h1 = static_cast<GLfloat>(i) * hdiv;
        w1 = wdiv;
        if (i % 5 == 0) w1 = static_cast<GLfloat>(w1 * 2.5);
        if (i % 10 == 0) w1 = static_cast<GLfloat>(w1 * 2.0);
        if (w1 > 3.5) {
          // don't draw tiny marks
          glVertex3f(x - w1, y + h1, z);
          glVertex3f(x + w1, y + h1, z);
          glVertex3f(x - w1, y - h1, z);
          glVertex3f(x + w1, y - h1, z);
        }
      }
    }
  }

  double tanfov = (gameView != nullptr ? gameView->fov(true) : 0.0f);
  GLfloat aspect = static_cast<GLfloat>(
      (gameView != nullptr ? gameView->getViewSize() : NSSize{}).width /
      (gameView != nullptr ? gameView->getViewSize() : NSSize{}).height);
  if (aspect < 4.0 / 3.0) {
    tanfov *= 0.75 * aspect;
  }
  double cosfov = 1.0 / sqrt(1 + tanfov * tanfov);
  double sinfov = tanfov * cosfov;

  switch (v_dir) {
    case oo::ViewID::kBreakPattern:
    case oo::ViewID::kGUIDisplay:
    case oo::ViewID::kForward:
    case oo::ViewID::kNone:
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x - ww * sinfov),
                 static_cast<GLfloat>(y + hh * cosfov), z);
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x + ww * sinfov),
                 static_cast<GLfloat>(y + hh * cosfov), z);
      break;

    case oo::ViewID::kAft:
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x - ww * sinfov),
                 static_cast<GLfloat>(y - hh * cosfov), z);
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x + ww * sinfov),
                 static_cast<GLfloat>(y - hh * cosfov), z);
      break;

    case oo::ViewID::kPort:
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x - ww * cosfov),
                 static_cast<GLfloat>(y + hh * sinfov), z);
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x - ww * cosfov),
                 static_cast<GLfloat>(y - hh * sinfov), z);
      break;

    case oo::ViewID::kStarboard:
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x + ww * cosfov),
                 static_cast<GLfloat>(y + hh * sinfov), z);
      glVertex3f(x, y, z);
      glVertex3f(static_cast<GLfloat>(x + ww * cosfov),
                 static_cast<GLfloat>(y - hh * sinfov), z);
      break;

    case oo::ViewID::kCustom:
      // Upstream draws no view lines in a custom view.
      break;
  }
  OOGLEND();

  OOVerifyOpenGLState();
}

static void DrawSpecialOval(GLfloat x, GLfloat y, GLfloat z, NSSize siz,
                            GLfloat step, GLfloat* color4v) {
  GLfloat ww = static_cast<GLfloat>(0.5 * siz.width);
  GLfloat hh = static_cast<GLfloat>(0.5 * siz.height);
  GLfloat theta;
  GLfloat delta;
  GLfloat s;

  delta = static_cast<GLfloat>(step * std::numbers::pi / 180.0f);

  OOGLBEGIN(GL_LINE_LOOP);
  for (theta = 0.0f; theta < (2.0f * std::numbers::pi); theta += delta) {
    s = sin(theta);
    glColor4f(color4v[0], color4v[1], color4v[2], fabs(s * color4v[3]));
    glVertex3f(x + ww * s, y + hh * cos(theta), z);
  }
  OOGLEND();
}

/*	The beacon icons. OOPolygonSprite's OOHUDBeaconIcon category is a free
   function on the converted sprite, which the sprite's OOHUDBeaconIcon member
   calls (the entities hold their beacon drawables by the C++ interface).
*/
void oo::PolygonSprite::drawHUDBeaconIconAt(NSPoint where, NSSize size,
                                            GLfloat alpha, GLfloat z) {
  oo::PolygonSpriteDrawHUDBeaconIcon(this, where, size, alpha, z);
}

namespace oo {

void PolygonSpriteDrawHUDBeaconIcon(PolygonSprite* sprite, NSPoint where,
                                    NSSize size, GLfloat alpha, GLfloat z) {
  GLfloat x = static_cast<GLfloat>(where.x - size.width);
  GLfloat y = static_cast<GLfloat>(where.y - 1.5 * size.height);

  GLfloat ox = static_cast<GLfloat>(x - size.width * 0.5);
  GLfloat oy = static_cast<GLfloat>(y - size.height * 0.5);
  GLfloat width = static_cast<GLfloat>(size.width * (1.0f / 6.0f));
  GLfloat height = static_cast<GLfloat>(size.height * (1.0f / 6.0f));

  GLPushModelView();
  GLTranslateModelView(make_vector(ox, oy, z));
  GLScaleModelView(make_vector(width, height, 1.0f));
  sprite->drawFilled();
  glColor4f(0.0, 0.0, 0.0, static_cast<GLfloat>(0.5 * alpha));
  sprite->drawOutline();
  GLPopModelView();
}

}  // namespace oo

oo::HUDBeaconCodeIcon::HUDBeaconCodeIcon(const std::string& text) {
  _text = text;
}

void oo::HUDBeaconCodeIcon::drawHUDBeaconIconAt(NSPoint where, NSSize size,
                                                GLfloat /*alpha*/, GLfloat z) {
  oo::DrawString(_text, static_cast<GLfloat>(where.x - 2.5 * size.width),
                 static_cast<GLfloat>(where.y - 3.0 * size.height), z,
                 NSMakeSize(size.width * 2, size.height * 2));
}

namespace {

void SetGLColourFromInfo(const oo::PList& info, std::string_view key,
                         const GLfloat defaultColor[4], GLfloat alpha) {
  std::shared_ptr<oo::Color> color;
  const oo::PList colorDesc = PListForKeyIn(info, key);
  if (!colorDesc.isNull()) {
    color = oo::Color::colorWithDescription(colorDesc);
    if (color != nullptr) {
      GLfloat ioColor[4];
      color->getRed(&ioColor[0], &ioColor[1], &ioColor[2], &ioColor[3]);
      GLColorWithOverallAlpha(ioColor, alpha);
      return;
    }
  }
  GLColorWithOverallAlpha(defaultColor, alpha);
}

void GetRGBAArrayFromInfo(const oo::PList& info, GLfloat ioColor[4]) {
  std::shared_ptr<oo::Color> color;

  // First, look for general colour specifier.
  const oo::PList colorDesc = PListForKeyIn(info, kRgbColorKey);
  if (!colorDesc.isNull() && info.find(kAlphaKey) == nullptr) {
    color = oo::Color::colorWithDescription(colorDesc);
    if (color != nullptr) {
      color->getRed(&ioColor[0], &ioColor[1], &ioColor[2], &ioColor[3]);
      return;
    }
  }

  // Failing that, look for rgb_color and alpha.
  const oo::PList* components = info.get<oo::PList::Array>(kRgbColorKey);
  if (components != nullptr && components->count() == 3) {
    ioColor[0] = components->at<oo::NonNegative<float>>(0);
    ioColor[1] = components->at<oo::NonNegative<float>>(1);
    ioColor[2] = components->at<oo::NonNegative<float>>(2);
  }
  ioColor[3] = info.get<oo::NonNegative<float>>(kAlphaKey, ioColor[3]);
}

}  // namespace

// --- One-line calls into other classes.

void HeadUpDisplayUniverseGUISetGLColorFromSetting(
    const std::optional<std::string>& setting, oo::Color* defaultValue,
    GLfloat alpha) {
  UNIVERSE->getGui()->setGLColorFromSetting(setting, defaultValue, alpha);
}

bool oo::HudLastReticle(double windowXY[2], double sceneDirection[3]) {
  if (!sHaveReticle) return false;
  windowXY[0] = sReticleWindow[0];
  windowXY[1] = sReticleWindow[1];
  sceneDirection[0] = sReticleSceneDirection.x;
  sceneDirection[1] = sReticleSceneDirection.y;
  sceneDirection[2] = sReticleSceneDirection.z;
  return true;
}

// --- Sends of the reticles and waypoints (hudDrawReticleOnTarget(),
// hudDrawWaypoint(), hudRotateViewpointForVirtualDepth())

oo::GUIScreenID HeadUpDisplayPlayerGuiScreen(PlayerEntity* player) {
  return (player != nullptr ? player->guiScreen() : oo::GUIScreenID{});
}

HPVector HeadUpDisplayPlayerViewpointPosition(PlayerEntity* player) {
  return (player != nullptr ? player->viewpointPosition() : HPVector{});
}

GLfloat HeadUpDisplayPlayerWeaponRange(PlayerEntity* player) {
  return (player != nullptr ? player->getWeaponRange() : 0.0f);
}

std::optional<std::string> HeadUpDisplayPlayerDialTargetName(
    PlayerEntity* player) {
  return (player != nullptr ? player->dialTargetName()
                            : std::optional<std::string>());
}

double HeadUpDisplayPlayerClockTimeAdjusted(PlayerEntity* player) {
  return (player != nullptr ? player->clockTimeAdjusted() : 0.0);
}

Vector HeadUpDisplayPlayerCustomViewForwardVector(PlayerEntity* player) {
  return (player != nullptr ? player->getCustomViewForwardVector() : Vector{});
}

Vector HeadUpDisplayPlayerCustomViewUpVector(PlayerEntity* player) {
  return (player != nullptr ? player->getCustomViewUpVector() : Vector{});
}

Quaternion HeadUpDisplayPlayerCustomViewQuaternion(PlayerEntity* player) {
  return (player != nullptr ? player->getCustomViewQuaternion() : Quaternion{});
}

oo::Matrix HeadUpDisplayPlayerRotationMatrix(PlayerEntity* player) {
  return (player != nullptr ? player->rotationMatrix() : oo::Matrix{});
}

// The members of the entities, null-safe (a null entity answers the default).
bool HeadUpDisplayEntityIsShip(Entity* entity) {
  return oo::EntityIsShip(entity);
}

bool HeadUpDisplayEntityIsWormhole(Entity* entity) {
  return entity != nullptr && entity->getIsWormhole();
}

bool HeadUpDisplayEntityIsVisualEffect(Entity* entity) {
  return entity != nullptr && entity->getIsVisualEffect();
}

HPVector HeadUpDisplayEntityPosition(Entity* entity) {
  return entity != nullptr ? entity->getPosition() : kZeroHPVector;
}

GLfloat HeadUpDisplayEntityCollisionRadius(Entity* entity) {
  return entity != nullptr ? entity->collisionRadius() : 0.0f;
}

Quaternion HeadUpDisplayEntityOrientation(Entity* entity) {
  return entity != nullptr ? entity->getOrientation() : Quaternion{};
}

std::optional<std::string> HeadUpDisplayShipScanDescription(ShipEntity* ship) {
  return (ship != nullptr ? ship->scanDescription()
                          : std::optional<std::string>());
}

bool HeadUpDisplayShipIsCloaked(ShipEntity* ship) {
  return (ship != nullptr ? ship->isCloaked() : false);
}

bool HeadUpDisplayShipIsHostileToPlayer(ShipEntity* ship) {
  return (((ship != nullptr ? ship->hasHostileTarget() : false)) &&
          ((ship != nullptr ? ship->primaryTarget()
                            : static_cast<Entity*>(nullptr)) == PLAYER));
}

GLfloat* HeadUpDisplayShipScannerDisplayColor(ShipEntity* ship, bool isHostile,
                                              bool flash) {
  return (ship != nullptr
              ? ship->scannerDisplayColorForShip(
                    PLAYER, isHostile, flash,
                    (ship != nullptr ? ship->scannerDisplayColor1()
                                     : static_cast<oo::Color*>(nullptr)),
                    (ship != nullptr ? ship->scannerDisplayColor2()
                                     : static_cast<oo::Color*>(nullptr)),
                    (ship != nullptr ? ship->scannerDisplayColorHostile1()
                                     : static_cast<oo::Color*>(nullptr)),
                    (ship != nullptr ? ship->scannerDisplayColorHostile2()
                                     : static_cast<oo::Color*>(nullptr)))
              : static_cast<GLfloat*>(nullptr));
}

GLfloat* HeadUpDisplayVisualEffectScannerDisplayColor(
    oo::VisualEffectEntity* vis, bool flash) {
  return (vis != nullptr ? vis->scannerDisplayColorForShip(
                               flash, vis->scannerDisplayColor1(),
                               vis->scannerDisplayColor2())
                         : static_cast<GLfloat*>(nullptr));
}

WORMHOLE_SCANINFO HeadUpDisplayWormholeScanInfo(WormholeEntity* wormhole) {
  return (wormhole != nullptr ? wormhole->scanInfo() : WORMHOLE_SCANINFO{});
}

double HeadUpDisplayWormholeEstimatedArrivalTime(WormholeEntity* wormhole) {
  return (wormhole != nullptr ? wormhole->estimatedArrivalTime() : 0.0);
}

double HeadUpDisplayWormholeExpiryTime(WormholeEntity* wormhole) {
  return (wormhole != nullptr ? wormhole->expiryTime() : 0.0);
}

oo::TimeAbsolute HeadUpDisplayUniverseGetTime() {
  return (UNIVERSE != nullptr ? UNIVERSE->getTime() : 0.0);
}

const oo::PList* HeadUpDisplayUniverseDescriptions() {
  return (UNIVERSE != nullptr ? UNIVERSE->descriptions() : nullptr);
}

oo::ViewID HeadUpDisplayUniverseViewDirection() {
  return (UNIVERSE != nullptr ? UNIVERSE->getViewDirection() : oo::ViewID{});
}

Entity* HeadUpDisplayUniverseFirstEntityTargetedByPlayer() {
  return (UNIVERSE != nullptr ? UNIVERSE->firstEntityTargetedByPlayer()
                              : nullptr);
}

Entity* HeadUpDisplayUniverseFirstEntityTargetedByPlayerPrecisely() {
  return (UNIVERSE != nullptr ? UNIVERSE->firstEntityTargetedByPlayerPrecisely()
                              : nullptr);
}
