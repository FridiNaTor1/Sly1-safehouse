#pragma once
#include "jt.h"
#include <vector>
#ifdef CANE_MULTIPLAYER
#include "network/engine.h"
#include "network/players.h"
#endif

// World AI, enemies and hazards update without a player scope, where PpoCur()
// and g_pjt only name the host's avatar. On the host these resolve every
// participant instead. Inside a player's callback scope, offline, on clients
// (which never decide these outcomes) and during native competition ticks
// they reduce to the retail PpoCur()/g_pjt.

// Unscoped host code must consider every participant.
inline bool FTargetAllPlayers()
{
#ifdef CANE_MULTIPLAYER
    return cane::coop::onlineHost() && cane::coop::scopedPlayerId() == 0;
#else
    return false;
#endif
}

// Nearest living, not-dying avatar of this stage's playable class (chase,
// aim and look-at targets). Null online when nobody can be targeted.
inline PO* PpoNearestPlayer(ALO* palo)
{
#ifdef CANE_MULTIPLAYER
    if (FTargetAllPlayers() && palo) {
        auto* avatar = cane::coop::playerAvatar(cane::coop::playerOwner(PpoCur()));
        return cane::coop::nearestLivingAvatar(palo, avatar ? uint32_t(avatar->pvtlo->cid) : 0);
    }
#endif
    return PpoCur();
}

// Nearest living, not-dying Sly.
inline JT* PjtNearestPlayer(ALO* palo)
{
#ifdef CANE_MULTIPLAYER
    if (FTargetAllPlayers() && palo)
        return static_cast<JT*>(cane::coop::nearestLivingAvatar(palo, CID_JT));
#endif
    return g_pjt;
}

// Every participant avatar that proximity, contact and avoidance tests see.
inline std::vector<PO*> ApoPlayers(SW* psw)
{
#ifdef CANE_MULTIPLAYER
    if (FTargetAllPlayers()) return cane::coop::livingAvatars(psw);
#endif
    PO* ppo = PpoCur();
    return ppo ? std::vector<PO*>{ ppo } : std::vector<PO*>{};
}

inline std::vector<JT*> ApjtPlayers(SW* psw)
{
#ifdef CANE_MULTIPLAYER
    if (FTargetAllPlayers()) return cane::coop::livingPlayers(psw);
#endif
    return g_pjt ? std::vector<JT*>{ g_pjt } : std::vector<JT*>{};
}

// Identity: is this some participant's current avatar / Sly (retail: the one).
inline bool FIsPlayerPo(const void* pv)
{
#ifdef CANE_MULTIPLAYER
    if (cane::coop::onlineHost()) {
        auto* palo = static_cast<ALO*>(const_cast<void*>(pv));
        const auto id = palo ? cane::coop::playerOwner(palo) : 0;
        return id && cane::coop::playerAvatar(id) == palo;
    }
#endif
    return pv != nullptr && pv == static_cast<const void*>(PpoCur());
}

inline bool FIsPlayerJt(const void* pv)
{
#ifdef CANE_MULTIPLAYER
    if (cane::coop::onlineHost()) {
        auto* palo = static_cast<ALO*>(const_cast<void*>(pv));
        const auto id = palo ? cane::coop::playerOwner(palo) : 0;
        return id && static_cast<ALO*>(cane::coop::playerActor(id)) == palo;
    }
#endif
    return pv != nullptr && pv == static_cast<const void*>(g_pjt);
}

// The Sly behind an attack source (Sly himself, his cane or move effect).
// Unowned sources keep the retail g_pjt.
inline JT* PjtPlayerSource(LO* ploSource)
{
#ifdef CANE_MULTIPLAYER
    if (cane::coop::onlineHost() && ploSource && FIsBasicDerivedFrom(ploSource, CID_ALO))
        if (const auto id = cane::coop::playerOwner(static_cast<ALO*>(ploSource)))
            if (JT* pjt = cane::coop::playerActor(id)) return pjt;
#endif
    return g_pjt;
}
