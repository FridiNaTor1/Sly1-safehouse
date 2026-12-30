#pragma once
#include <cmath>

// The angles of the movement code. Linux' and Windows' float sin / acos / atan2 differ in the last bit for some
// inputs, and players' machines have to agree: a multiplayer build takes ThiefRush's versions (double precision,
// rounded once), any other build the standard ones.
#ifdef CANE_MULTIPLAYER
#include "platform/movement_trig.h"
namespace movetrig
{
using cane::movement::trig::sin;
using cane::movement::trig::cos;
using cane::movement::trig::acos;
using cane::movement::trig::asin;
using cane::movement::trig::atan2;
}
#else
namespace movetrig
{
inline float sin(float rad) { return std::sin(rad); }
inline float cos(float rad) { return std::cos(rad); }
inline float acos(float g) { return std::acos(g); }
inline float asin(float g) { return std::asin(g); }
inline float atan2(float y, float x) { return std::atan2(y, x); }
}
#endif
