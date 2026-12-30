#pragma once
// SafeHouse only (CANE_TROPHIES, which SafeHouse's own build sets; CANE_SAFEHOUSE alone has no trophies, so that another
// game on this code has none either): Sly 1's trophies, the set of The Sly Collection, given by the state of the
// current game (trophies.cpp has the table; SafeHouse's docs/TROPHIES.md). Debug mode, cheats and mods never block them,
// and there is no sound.
#if defined(CANE_TROPHIES)
void ShTrophiesStart();       // main.cpp, the user folder and the settings known
void ShTrophiesStop();
void ShTrophyCoin();          // coin.cpp, a coin collected: the balance before the 100th coin sets it back to 0
void ShTrophySaveLoaded();    // save.cpp, a save became the current game
void ShTrophiesFrame();       // main.cpp, each frame after the HUD: what is new, and the message
#else
inline void ShTrophyCoin() {}
inline void ShTrophySaveLoaded() {}
#endif
