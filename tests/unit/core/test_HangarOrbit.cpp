/*	test_HangarOrbit.cpp
        Unit tests for oo::HangarOrbit (src/Core/HangarOrbit.h), the camera
   orbit of the docked hangar screen. The camera looks down +Z from the
   origin; the ship sits at (0, 0, distance) and the hangar is rotated about
   it, so these tests check where points around the ship land in view space.
   Run: tests/run.sh unit
*/

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

#include "HangarOrbit.h"
#include "Maths.h"

// The test links the whole game but main, which defines the debug flags.
#ifndef NDEBUG
uint32_t gDebugFlags = 0;
#endif

namespace {

constexpr float kTolerance = 1e-4f;

void ExpectNear(Vector actual, Vector expected) {
  EXPECT_NEAR(actual.x, expected.x, kTolerance);
  EXPECT_NEAR(actual.y, expected.y, kTolerance);
  EXPECT_NEAR(actual.z, expected.z, kTolerance);
}

void ExpectMatrixNear(oo::Matrix a, oo::Matrix b) {
  for (int i = 0; i < 4; ++i) {
    for (int j = 0; j < 4; ++j) EXPECT_NEAR(a.m[i][j], b.m[i][j], kTolerance);
  }
}

oo::HangarOrbit Level(float distance) {
  oo::HangarOrbit orbit;
  orbit.yaw = 0.0f;
  orbit.pitch = 0.0f;
  orbit.distance = distance;
  return orbit;
}

}  // namespace

TEST(HangarOrbit, levelOrbitPutsTheShipStraightAhead) {
  const oo::HangarOrbit orbit = Level(50.0f);
  ExpectNear(orbit.ToView(kZeroVector), make_vector(0.0f, 0.0f, 50.0f));
  ExpectNear(orbit.ToView(make_vector(1.0f, 2.0f, 3.0f)),
             make_vector(1.0f, 2.0f, 53.0f));
  const Quaternion q = orbit.SceneRotation();
  EXPECT_NEAR(q.w, 1.0f, kTolerance);
}

TEST(HangarOrbit, zeroDragChangesNothing) {
  oo::HangarOrbit orbit = Level(10.0f);
  orbit.ApplyDrag(0.0f, 0.0f);
  EXPECT_EQ(orbit.yaw, 0.0f);
  EXPECT_EQ(orbit.pitch, 0.0f);
}

TEST(HangarOrbit, positivePitchLiftsTheCameraAboveTheShip) {
  oo::HangarOrbit orbit = Level(10.0f);
  orbit.pitch = 0.5f;
  // Seen from above, the point over the ship comes nearer and the point under
  // it moves away.
  EXPECT_LT(orbit.ToView(make_vector(0.0f, 1.0f, 0.0f)).z, 10.0f);
  EXPECT_GT(orbit.ToView(make_vector(0.0f, -1.0f, 0.0f)).z, 10.0f);
  // And the point over the ship is still above it on screen.
  EXPECT_GT(orbit.ToView(make_vector(0.0f, 1.0f, 0.0f)).y, 0.0f);
}

TEST(HangarOrbit, positiveYawSwingsTheCameraTowardHangarPlusX) {
  oo::HangarOrbit orbit = Level(10.0f);
  orbit.yaw = 0.5f;
  EXPECT_LT(orbit.ToView(make_vector(1.0f, 0.0f, 0.0f)).z, 10.0f);
  EXPECT_GT(orbit.ToView(make_vector(-1.0f, 0.0f, 0.0f)).z, 10.0f);
  // Yaw is about the hangar's vertical: heights do not change.
  EXPECT_NEAR(orbit.ToView(make_vector(1.0f, 0.0f, 0.0f)).y, 0.0f, kTolerance);
}

TEST(HangarOrbit, halfTurnOfYawLooksFromTheOtherSide) {
  oo::HangarOrbit orbit = Level(10.0f);
  orbit.yaw = static_cast<float>(std::numbers::pi);
  ExpectNear(orbit.ToView(make_vector(0.0f, 0.0f, 1.0f)),
             make_vector(0.0f, 0.0f, 9.0f));
  ExpectNear(orbit.ToView(make_vector(1.0f, 0.0f, 0.0f)),
             make_vector(-1.0f, 0.0f, 10.0f));
}

TEST(HangarOrbit, dragAcrossTheWholeScreenIsOneTurn) {
  // The virtual joystick spans about -0.5..0.5, so a full-width drag is 1.0.
  oo::HangarOrbit orbit = Level(10.0f);
  orbit.ApplyDrag(1.0f, 0.0f);
  EXPECT_NEAR(orbit.yaw, 2.0f * static_cast<float>(std::numbers::pi), kTolerance);
  orbit.ApplyDrag(-0.25f, 0.0f);
  EXPECT_NEAR(orbit.yaw, 1.5f * static_cast<float>(std::numbers::pi), kTolerance);
}

TEST(HangarOrbit, pitchStopsAtBothLimits) {
  oo::HangarOrbit orbit = Level(10.0f);
  orbit.ApplyDrag(0.0f, 10.0f);
  EXPECT_EQ(orbit.pitch, oo::HangarOrbit::kMaxPitch);
  orbit.ApplyDrag(0.0f, -20.0f);
  EXPECT_EQ(orbit.pitch, oo::HangarOrbit::kMinPitch);
  EXPECT_LT(oo::HangarOrbit::kMinPitch, 0.0f);
  EXPECT_GT(oo::HangarOrbit::kMaxPitch, 0.0f);
  EXPECT_LT(oo::HangarOrbit::kMaxPitch, static_cast<float>(std::numbers::pi / 2));
}

TEST(HangarOrbit, zoomStopsAtBothLimits) {
  oo::HangarOrbit orbit = Level(20.0f);
  orbit.ApplyZoom(1.0f, 10.0f, 40.0f);
  EXPECT_LT(orbit.distance, 20.0f);  // wheel up moves in
  orbit.ApplyZoom(100.0f, 10.0f, 40.0f);
  EXPECT_EQ(orbit.distance, 10.0f);
  orbit.ApplyZoom(-100.0f, 10.0f, 40.0f);
  EXPECT_EQ(orbit.distance, 40.0f);
}

TEST(HangarOrbit, theCameraIsWhereTheViewOriginIs) {
  oo::HangarOrbit orbit = Level(20.0f);
  orbit.yaw = 1.1f;
  orbit.pitch = 0.4f;
  ExpectNear(orbit.ToView(orbit.CameraPosition()), kZeroVector);
  EXPECT_NEAR(orbit.CameraPosition().y, 20.0f * std::sin(0.4f), kTolerance);
  EXPECT_NEAR(magnitude(orbit.CameraPosition()), 20.0f,
              kTolerance);
}

TEST(HangarOrbit, theCameraStaysBetweenFloorAndCeiling) {
  oo::HangarOrbit orbit = Level(100.0f);
  orbit.pitch = oo::HangarOrbit::kMinPitch;
  orbit.KeepCameraBetween(-5.0f, 50.0f);
  EXPECT_GE(orbit.CameraPosition().y, -5.0f - kTolerance);
  orbit.pitch = oo::HangarOrbit::kMaxPitch;
  orbit.KeepCameraBetween(-5.0f, 50.0f);
  EXPECT_LE(orbit.CameraPosition().y, 50.0f + kTolerance);
  // A camera already between them is left alone.
  orbit.pitch = 0.2f;
  orbit.KeepCameraBetween(-5.0f, 50.0f);
  EXPECT_EQ(orbit.pitch, 0.2f);
  // A floor above the reach of the orbit lifts the camera as high as it goes.
  orbit.distance = 10.0f;
  orbit.KeepCameraBetween(20.0f, 50.0f);
  EXPECT_EQ(orbit.pitch, oo::HangarOrbit::kMaxPitch);
}

TEST(HangarOrbit, orientationTurnsWithThePositions) {
  // An entity drawn with ToView(position) and ToView(orientation) must keep
  // its points where the hangar rotation puts them: a point p of the entity
  // is at position + p * M(orientation) in hangar space.
  oo::HangarOrbit orbit = Level(30.0f);
  orbit.yaw = 0.7f;
  orbit.pitch = 0.3f;
  Quaternion own = make_quaternion(0.9f, 0.1f, -0.3f, 0.2f);
  quaternion_normalize(&own);
  const Vector position = make_vector(4.0f, -2.0f, 1.0f);
  const Vector local = make_vector(0.5f, 1.5f, -2.5f);

  const Vector inHangar = vector_add(
      position, oo::VectorMultiplyMatrix(local, oo::MatrixForQuaternionRotation(own)));
  const Vector viaEntity = vector_add(
      orbit.ToView(position),
      oo::VectorMultiplyMatrix(
          local, oo::MatrixForQuaternionRotation(orbit.ToView(own))));
  ExpectNear(viaEntity, orbit.ToView(inHangar));

  ExpectMatrixNear(
      oo::MatrixForQuaternionRotation(orbit.ToView(own)),
      oo::MatrixMultiply(oo::MatrixForQuaternionRotation(own),
                         oo::MatrixForQuaternionRotation(orbit.SceneRotation())));
}
