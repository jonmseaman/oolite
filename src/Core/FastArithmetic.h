/*

OOFastArithmetic.h

Mathematical framework for Oolite.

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

#include <cstdint>

#include "MathsBase.h"

#if !defined(__GNUC__)
#include <bit>
#endif

/* Clamp to range. */
namespace oo {

inline float Clamp_0_1_f(float value) INLINE_CONST_FUNC;
inline float Clamp_n1_1_f(float value) INLINE_CONST_FUNC;
inline double Clamp_0_1_d(double value) INLINE_CONST_FUNC;
inline float Clamp_0_max_f(float value, float max) INLINE_CONST_FUNC;
inline double Clamp_0_max_d(double value, double max) INLINE_CONST_FUNC;

/* Round integer up to nearest power of 2.
   The expression has no defined value for 1 (__builtin_clz(0)) nor for 0 and
   values above the high bit (a shift by -1). Those inputs return what the
   optimised x86-64 build has always returned for them, so debug and release
   agree: 2 for 1, and 1 for 0 and for values above the high bit (not 0, as an
   older note here said). */
#if defined(__GNUC__)
#define OO_COUNT_LEADING_ZEROS_32(x) __builtin_clz(x)
#define OO_COUNT_LEADING_ZEROS_64(x) __builtin_clzll(x)
#else
// cl.exe has no __builtin_clz. value - 1 is never 0 here (1 returns early), so
// std::countl_zero gives the same count.
#define OO_COUNT_LEADING_ZEROS_32(x) std::countl_zero(static_cast<uint32_t>(x))
#define OO_COUNT_LEADING_ZEROS_64(x) std::countl_zero(static_cast<uint64_t>(x))
#endif

inline INLINE_CONST_FUNC uint32_t RoundUpToPowerOf2_32(uint32_t value) {
  if (value == 1) return 2;
  int zeros = OO_COUNT_LEADING_ZEROS_32(value - 1);
  return (zeros == 0) ? 1 : 0x80000000U >> (zeros - 1);
}

inline INLINE_CONST_FUNC uint64_t RoundUpToPowerOf2_64(uint64_t value) {
  if (value == 1) return 2;
  int zeros = OO_COUNT_LEADING_ZEROS_64(value - 1);
  return (zeros == 0) ? 1 : 0x8000000000000000ULL >> (zeros - 1);
}

}  // namespace oo

namespace oo {

inline INLINE_CONST_FUNC std::size_t RoundUpToPowerOf2_NS(std::size_t value) {
  return RoundUpToPowerOf2_64(value);
}

}  // namespace oo

namespace oo {

inline float Clamp_0_1_f(float value) {
  return static_cast<float>(fmax(0.0f, fmin(value, 1.0f)));
}

inline float Clamp_n1_1_f(float value) {
  return static_cast<float>(fmax(-1.0f, fmin(value, 1.0f)));
}

inline double Clamp_0_1_d(double value) {
  return fmax(0.0f, fmin(value, 1.0f));
}

inline float Clamp_0_max_f(float value, float max) {
  return static_cast<float>(fmax(0.0f, fmin(value, max)));
}

inline double Clamp_0_max_d(double value, double max) {
  return fmax(0.0, fmin(value, max));
}

}  // namespace oo
