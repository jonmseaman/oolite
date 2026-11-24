/*

HangarOrbit.cpp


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

#include "HangarOrbit.h"

#include <algorithm>
#include <cmath>

namespace oo {

void HangarOrbit::ApplyDrag(float dx, float dy) {
  yaw += dx * kRadiansPerDragUnit;
  pitch = std::clamp(pitch + dy * kRadiansPerDragUnit, kMinPitch, kMaxPitch);
}

void HangarOrbit::ApplyZoom(float wheel_delta, float min_distance,
                            float max_distance) {
  distance *= std::pow(1.0f - kZoomStep, wheel_delta);
  distance = std::clamp(distance, min_distance, max_distance);
}

void HangarOrbit::KeepCameraBetween(float floor_y, float ceiling_y) {
  if (distance <= 0.0f) return;
  // The camera's height is distance * sin(pitch).
  const float lowest = std::asin(std::clamp(floor_y / distance, -1.0f, 1.0f));
  const float highest =
      std::asin(std::clamp(ceiling_y / distance, -1.0f, 1.0f));
  const float low = std::clamp(lowest, kMinPitch, kMaxPitch);
  const float high = std::clamp(highest, low, kMaxPitch);
  pitch = std::clamp(pitch, low, high);
}

Vector HangarOrbit::CameraPosition() const {
  // The view origin, taken back into hangar space: the inverse of ToView.
  return VectorMultiplyMatrix(
      make_vector(0.0f, 0.0f, -distance),
      MatrixForQuaternionRotation(quaternion_conjugate(SceneRotation())));
}

Quaternion HangarOrbit::SceneRotation() const {
  // Entities map their points with p * M(q), and M(a) * M(b) == M(a * b), so
  // turning about the hangar's vertical first and then tipping the result
  // toward the camera is yaw_turn * pitch_turn. M(q) for q = (cos h, 0, -sin
  // h, 0) is MatrixForRotationY(2h); for (cos h, -sin h, 0, 0) it is
  // MatrixForRotationX(2h). The pitch turn is MatrixForRotationX(-pitch).
  const Quaternion yaw_turn =
      make_quaternion(std::cos(yaw * 0.5f), 0.0f, -std::sin(yaw * 0.5f), 0.0f);
  const Quaternion pitch_turn = make_quaternion(
      std::cos(pitch * 0.5f), std::sin(pitch * 0.5f), 0.0f, 0.0f);
  return quaternion_multiply(yaw_turn, pitch_turn);
}

Vector HangarOrbit::ToView(Vector hangar_point) const {
  const Vector turned = VectorMultiplyMatrix(
      hangar_point, MatrixForQuaternionRotation(SceneRotation()));
  return make_vector(turned.x, turned.y, turned.z + distance);
}

Quaternion HangarOrbit::ToView(Quaternion hangar_orientation) const {
  Quaternion result = quaternion_multiply(hangar_orientation, SceneRotation());
  quaternion_normalize(&result);
  return result;
}

}  // namespace oo
