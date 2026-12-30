// See trophies.h. The conditions are the PS3 version's own: it looks at the same values of the same game.
#include "trophies.h"
#if defined(CANE_TROPHIES)
#include <safehouse/trophies.h>
#include <safehouse/platform.h>

#include "../binoc.h"
#include "../clock.h"
#include "../content.h"
#include "../coin.h"
#include "../font.h"
#include "../fmv.h"
#include "../game.h"
#include "../gl.h"
#include "../prompt.h"
#include "../sw.h"
#include "../transition.h"
#include "../ui.h"
#include "../wipe.h"
#include "debugmenu.h"
#include "hudbox.h"
#include "settings.h"
#include "skipcut.h"

#include <algorithm>
#include <cstdlib>

namespace trophies = cane::trophies;

namespace
{
// ---- the conditions
// The vaults' flags (GRFVAULT) that a trophy asks for, all of them
struct VAULTTROPHY { int id; uint32_t grfvault; };
constexpr VAULTTROPHY s_avault[] =
{
	{ 1, 0x1 },           // Foxy Lady: the police file (the very first vault)
	{ 12, 0x2 },          // Dive Bomb
	{ 14, 0x8 },          // Take It Slow
	{ 16, 0x20 },         // Coin Sucker
	{ 8, 0x40 },          // Top Of The Morning
	{ 19, 0x80 },         // Freeze, You're It
	{ 20, 0x100 },        // Waterlogged
	{ 15, 0x200 },        // Now Ya See Me
	{ 13, 0x1000 },       // Slow Slacker
	{ 10, 0x2000 },       // Slytunkhamen Approves
	{ 17, 0x4000 },       // Spikes Suck
	{ 11, 0x10000 },      // Run like an Egyptian (Mz. Ruby's defeat)
	{ 5, 0x10000000 },    // Snowy Blueprints
	{ 6, 0x20000000 },    // Programmers Can Do Anything (watery blueprints)
	{ 7, 0x40000000 },    // French bulldog style (Muggshot's)
	{ 18, 0x80000000 },   // Singing Gator (voodoo blueprints)
	{ 25, 0x1008 },       // Time Stopper: both slow motion techniques
	{ 28, 0x12000 },      // Complete Darkness: both shadow techniques
	{ 35, 0x12 },         // Nimble Like A Thief: both dives
	{ 30, 0xF0000000 },   // Meeting The Ancestors: every blueprint
	{ 32, 0xF000FFFF },   // Greedy Raccoon: every vault
};
struct WORLDTROPHY { int id; int gameworld; int fws; };
constexpr WORLDTROPHY s_aworld[] =
{
	{ 26, GAMEWORLD_Underwater, FWS_Visited }, { 27, GAMEWORLD_Muggshot, FWS_Visited }, { 29, GAMEWORLD_Voodoo, FWS_Visited },
	{ 31, GAMEWORLD_Clockwerk, FWS_Visited },
	{ 21, GAMEWORLD_Underwater, FWS_Complete }, { 22, GAMEWORLD_Muggshot, FWS_Complete }, { 23, GAMEWORLD_Voodoo, FWS_Complete },
	{ 24, GAMEWORLD_Snow, FWS_Complete }, { 33, GAMEWORLD_Clockwerk, FWS_Complete },
};

// The values that the trophies look at
struct STATE
{
	int ccoin = -1;
	uint32_t grfvault = 0;
	int grfgs = 0;
	int afws[GAMEWORLD_Max] = {};
	bool operator==(const STATE&) const = default;
};
STATE s_state;        // as last looked at
int s_ccoinMost = 0;  // the highest balance since then

STATE StateNow()
{
	STATE st;
	st.ccoin = g_pgsCur->ccoin;
	st.grfvault = static_cast<uint32_t>(GetAvailableVaultFlags());
	st.grfgs = g_pgsCur->grfgs & FGS_AllClues;
	for (int i = 0; i < GAMEWORLD_Max; ++i)
		st.afws[i] = g_pgsCur->aws[i].fws & (FWS_Visited | FWS_Complete);
	return st;
}

trophies::Proof ProofNow()
{
	const STATE& st = s_state;
	trophies::Proof proof = trophies::Bit(9);   // Sucker Punched!: the game runs
	const int ccoin = std::max(st.ccoin, s_ccoinMost);
	if (ccoin >= 1) proof |= trophies::Bit(2);    // Coin Collector
	if (ccoin >= 60) proof |= trophies::Bit(3);   // Coin Recycler
	if (ccoin >= 99) proof |= trophies::Bit(4);   // Coins, Coins Everywhere!
	for (const VAULTTROPHY& v : s_avault)
		if ((st.grfvault & v.grfvault) == v.grfvault) proof |= trophies::Bit(v.id);
	if (st.grfgs & FGS_AllClues) proof |= trophies::Bit(34);   // Bottle Hoarder: every clue bottle of a level
	for (const WORLDTROPHY& w : s_aworld)
		if (st.afws[w.gameworld] & w.fws) proof |= trophies::Bit(w.id);
	return proof;
}

// ---- the message
GLuint s_tex = 0;
unsigned s_serial = 0;

// Not over films, scenes, conversations, prompts, menus and level changes: it waits for them.
bool FMayShow()
{
	return g_ui.uis == UIS_Playing && g_wipe.wipes == WIPES_Idle && g_transition.m_fPending == 0 && !FCutscenePending() &&
		!g_prompt.fActive && g_prompt.blots == BLOTS_Hidden && !FShSkipSceneLive() && g_binoc.pdialogPlaying == nullptr &&
		!FShDebugHasInput();
}

void DrawMessage(float dt)
{
	const trophies::Line* pline = trophies::Message(dt, static_cast<int>(g_gl.height), static_cast<int>(HudBoxWidth() * 0.5f), FMayShow());
	if (pline == nullptr)
	{
		if (s_tex != 0 && !trophies::MessageWaiting())
		{
			glDeleteTextures(1, &s_tex);
			s_tex = 0;
		}
		return;
	}
	if (s_tex == 0 || s_serial != pline->serial)
	{
		if (s_tex != 0) glDeleteTextures(1, &s_tex);
		glGenTextures(1, &s_tex);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, s_tex);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pline->width, pline->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pline->rgba);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		s_serial = pline->serial;
	}
	// At the right of the HUD's box, under the row of the counters
	const float w = static_cast<float>(pline->width), h = static_cast<float>(pline->height);
	const float x = std::floor(HudRight() - w - 0.02f * g_gl.height + pline->slide * w), y = std::floor(0.2f * g_gl.height);
	glBlotShader.Use();
	g_pfont->SetupDraw();
	BindBlotTexture(s_tex);
	RenderGlyphQuad(x, y, w, h, 0.0f, 1.0f, 1.0f, 0.0f, glm::vec4(1.0f, 1.0f, 1.0f, pline->alpha));
}

std::string StrLanguage()
{
	switch (ContentPackage().language)
	{
	case CONTENT_LANGUAGE::French: return "fr";
	case CONTENT_LANGUAGE::German: return "de";
	case CONTENT_LANGUAGE::Spanish: return "es";
	case CONTENT_LANGUAGE::Italian: return "it";
	case CONTENT_LANGUAGE::Japanese: return "ja";
	case CONTENT_LANGUAGE::Korean: return "ko";
	default: return "en";
	}
}
}  // namespace

void ShTrophiesStart()
{
	trophies::Host host;
	host.game = host.component = "sly1";
	host.userDir = cane::UserDirectory();
	host.language = StrLanguage;
	host.messages = ShSettings().trophyMessages != 0;
	trophies::Start(host);
	trophies::Changed();   // (the first look: the game runs)
}

void ShTrophiesStop() { trophies::Stop(); }

void ShTrophyCoin() { s_ccoinMost = std::max(s_ccoinMost, g_pgsCur->ccoin); }

void ShTrophySaveLoaded()
{
	s_ccoinMost = 0;
	trophies::SaveLoaded();
}

void ShTrophiesFrame()
{
	if (g_psw == nullptr || g_pfont == nullptr || !trophies::Started())
		return;
	const STATE st = StateNow();
	if (!(st == s_state) || s_ccoinMost > st.ccoin)
	{
		s_state = st;
		trophies::Changed();
	}
	const float dt = std::min(g_clock.dtReal, 0.1f);
	trophies::Frame(dt, ProofNow);
	s_ccoinMost = 0;
	DrawMessage(dt);
}
#endif
