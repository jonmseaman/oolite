/*	test_GlyphString.cpp
        Unit tests for oo::GlyphString() (src/Core/Entities/GlyphString.h), the
   load screen's economy and government glyphs
   (PlayerEntity::showCommanderShip()).

        Pins: the string is the one byte printf's %c wrote, the code's low eight
   bits, NUL included; codes a saved game can hold that do not fit in a char
   (government 128 and up, economy 152 and up, which makes (7 - economy) + 16
   negative or past 127) give a byte instead of std::format's format_error.
   Run: tests/run.sh unit
*/

#include <string>

#include <gtest/gtest.h>

#include "GlyphString.h"

TEST(GlyphString, aGlyphNumberGivesThatOneByte) {
  EXPECT_TRUE(oo::GlyphString(0) == std::string(1, '\0'));
  EXPECT_TRUE(oo::GlyphString(0).size() == 1);
  EXPECT_TRUE(oo::GlyphString(23) == "\x17");
  EXPECT_TRUE(oo::GlyphString(127) == "\x7F");
}

TEST(GlyphString, aCodePastACharGivesItsLowByteAsPercentCDid) {
  EXPECT_TRUE(oo::GlyphString(200) == "\xC8");      // government 200
  EXPECT_TRUE(oo::GlyphString(255) == "\xFF");      // government 255
  EXPECT_TRUE(oo::GlyphString(7 - 200 + 16) == "\x4F");  // economy 200: -177
  EXPECT_TRUE(oo::GlyphString(7 - 255 + 16) == "\x18");  // economy 255: -232
}
