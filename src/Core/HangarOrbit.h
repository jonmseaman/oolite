/*

HangarOrbit.h

The camera orbit of the docked hangar screen. The GUI camera never moves: it
sits at the origin looking down +Z. The ship is placed at (0, 0, distance) and
the hangar is turned about it, which looks the same as the camera orbiting the
ship and keeps every entity's camera-relative position true for culling.

"Hangar space" has the ship at its origin, +Y up from the hangar floor.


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

#include "Maths.h"

namespace oo {

struct HangarOrbit {
  // How far the camera may swing below and above the ship, in radians. The
  // floor is below the ship, so the camera only dips a little under it.
  static constexpr float kMinPitch = -0.1f;
  static constexpr float kMaxPitch = 1.4f;
  // Radians per virtual-joystick unit: the joystick spans about -0.5..0.5, so
  // a drag across the whole screen is one turn.
  static constexpr float kRadiansPerDragUnit = 6.2831853f;
  // Each wheel step moves the camera this fraction of the way in.
  static constexpr float kZoomStep = 0.1f;

  // Positive yaw swings the camera toward hangar +X.
  float yaw = 0.6f;
  // Positive pitch lifts the camera above the ship.
  float pitch = 0.25f;
  // Distance from the camera to the ship, in metres.
  float distance = 0.0f;

  // Adds a drag of (dx, dy) joystick units to the yaw and pitch.
  void ApplyDrag(float dx, float dy);
  // Moves in for a positive wheel delta, out for a negative one, keeping the
  // distance within [min_distance, max_distance].
  void ApplyZoom(float wheel_delta, float min_distance, float max_distance);

  // Tips the camera up or down, as little as it can, so that its height in
  // hangar space is within [floor_y, ceiling_y]. Pitch stays within
  // [kMinPitch, kMaxPitch] whatever the heights.
  void KeepCameraBetween(float floor_y, float ceiling_y);

  // Where the camera is in hangar space: `distance` from the ship.
  Vector CameraPosition() const;
  // The rotation that takes hangar space into view space, as an orientation
  // for the hangar itself.
  Quaternion SceneRotation() const;
  // Where a hangar-space point is in view space.
  Vector ToView(Vector hangar_point) const;
  // The view-space orientation of an entity whose hangar-space orientation
  // is `hangar_orientation`.
  Quaternion ToView(Quaternion hangar_orientation) const;
};

}  // namespace oo
