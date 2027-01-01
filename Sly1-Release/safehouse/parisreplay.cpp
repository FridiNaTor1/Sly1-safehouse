#include "parisreplay.h"
#include "../game.h"
#include <utility>

namespace
{
constexpr int kLevelParis = WORLDLEVEL_2, kLevelHideout = WORLDLEVEL_3;   // (of GAMEWORLD_Intro)
// GS grfgs: the hints heard once in a game (the first clue bottles, the Hideout's, the first two vaults)
constexpr unsigned kGrfgsHints = 0x1F;

bool s_fOn = false, s_fEnded = false;
LS s_ls;              // the player's own record of Paris
int s_cvault = 0;     // the vaults opened in the intro (OpenVault counts each)
unsigned s_grfgs = 0;

void BringBack(GS& gs)
{
	WS& ws = gs.aws[GAMEWORLD_Intro];
	const float dt = ws.als[kLevelParis].dt;   // (the time played goes on)
	ws.als[kLevelParis] = s_ls;
	ws.als[kLevelParis].dt = dt;
	ws.cvault = s_cvault;
	gs.grfgs = static_cast<GRFGS>((static_cast<unsigned>(gs.grfgs) & ~kGrfgsHints) | s_grfgs);
}
}  // namespace

void ShParisReplayStart()
{
	WS& ws = g_pgsCur->aws[GAMEWORLD_Intro];
	s_ls = ws.als[kLevelParis];
	s_cvault = ws.cvault;
	s_grfgs = static_cast<unsigned>(g_pgsCur->grfgs) & kGrfgsHints;
	s_fOn = true;
	ws.als[kLevelParis] = LS{};
	ws.als[kLevelParis].dt = s_ls.dt;
}

bool FShParisReplay() { return s_fOn; }

void ShParisReplayLevel()
{
	if (!s_fOn || (g_pgsCur->gameWorldCur == GAMEWORLD_Intro && g_pgsCur->worldLevelCur == kLevelParis)) return;
	BringBack(*g_pgsCur);
	s_fOn = false;
	s_fEnded = true;
}

bool FShParisReplayEnded() { return std::exchange(s_fEnded, false); }

void ShParisReplayDrop() { s_fOn = s_fEnded = false; }

void ShParisReplaySave(GS& gs)
{
	if (!s_fOn) return;
	BringBack(gs);
	gs.gameWorldCur = GAMEWORLD_Intro;
	gs.worldLevelCur = static_cast<WORLDLEVEL>(kLevelHideout);
}
