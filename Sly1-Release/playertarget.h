#pragma once
#include "jt.h"
#include <vector>

// World AI, enemies and hazards update without a player scope, where PpoCur()
// and g_pjt only name the host's avatar. On the host these resolve every
// participant instead. Inside a player's callback scope, offline, on clients
// (which never decide these outcomes) and during native competition ticks
// they reduce to the retail PpoCur()/g_pjt.

// Unscoped host code must consider every participant.
inline bool FTargetAllPlayers()
{
    return false;
}

// Nearest living, not-dying avatar of this stage's playable class (chase,
// aim and look-at targets). Null online when nobody can be targeted.
inline PO* PpoNearestPlayer(ALO* palo)
{
    return PpoCur();
}

// Nearest living, not-dying Sly.
inline JT* PjtNearestPlayer(ALO* palo)
{
    return g_pjt;
}

// Every participant avatar that proximity, contact and avoidance tests see.
inline std::vector<PO*> ApoPlayers(SW* psw)
{
    PO* ppo = PpoCur();
    return ppo ? std::vector<PO*>{ ppo } : std::vector<PO*>{};
}

inline std::vector<JT*> ApjtPlayers(SW* psw)
{
    return g_pjt ? std::vector<JT*>{ g_pjt } : std::vector<JT*>{};
}

// Identity: is this some participant's current avatar / Sly (retail: the one).
inline bool FIsPlayerPo(const void* pv)
{
    return pv != nullptr && pv == static_cast<const void*>(PpoCur());
}

inline bool FIsPlayerJt(const void* pv)
{
    return pv != nullptr && pv == static_cast<const void*>(g_pjt);
}

// The Sly behind an attack source (Sly himself, his cane or move effect).
// Unowned sources keep the retail g_pjt.
inline JT* PjtPlayerSource(LO* ploSource)
{
    return g_pjt;
}
