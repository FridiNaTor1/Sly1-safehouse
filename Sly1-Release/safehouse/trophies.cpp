// See trophies.h. The conditions are the PS3 version's own: it looks at the same values of the same game.
#include "trophies.h"
#if defined(CANE_TROPHIES)
#include <safehouse/trophies.h>
#include <safehouse/platform.h>
#include <safehouse/touch_page.h>

#include "../binoc.h"
#include "../clock.h"
#include "../content.h"
#include "../coin.h"
#include "../font.h"
#include "../fmv.h"
#include "../game.h"
#include "../Input.h"
#include "../gl.h"
#include "../prompt.h"
#include "../sound.h"
#include "../sw.h"
#include "../transition.h"
#include "../ui.h"
#include "../wipe.h"
#include "debugmenu.h"
#include "hudbox.h"
#include "mouseinput.h"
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

// The picture's texture, made anew when its serial changed
void ShowPicture(GLuint& tex, unsigned& serialTex, const uint8_t* rgba, int width, int height, unsigned serial)
{
	if (tex != 0 && serialTex == serial)
		return;
	if (tex != 0) glDeleteTextures(1, &tex);
	glGenTextures(1, &tex);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, tex);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	serialTex = serial;
}

// The on-screen pad is the one in use: its joystick is the last id (touch.cpp). SLY2N_TOUCHPANEL=1: as if, for pictures.
bool FTouchPad()
{
	static const bool s_fTest = std::getenv("SLY2N_TOUCHPANEL") != nullptr;
	return s_fTest || g_joy.joystickId == GLFW_JOYSTICK_LAST;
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
	ShowPicture(s_tex, s_serial, pline->rgba, pline->width, pline->height, pline->serial);
	// At the right of the HUD's box, under the row of the counters
	const float w = static_cast<float>(pline->width), h = static_cast<float>(pline->height);
	float xRight = HudRight() - 0.02f * g_gl.height;
	if (FTouchPad())   // (left of the on-screen R1 and R2)
		xRight = std::min(xRight, g_gl.width - 0.32f * g_gl.height);
	const float x = std::floor(xRight - w + pline->slide * w), y = std::floor(0.2f * g_gl.height);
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

// ---- the page
namespace
{
GLuint s_texPage = 0;
unsigned s_serialPage = 0;

void PageSound() { StartSound(static_cast<SFXID>(121), nullptr, nullptr, nullptr, 3000.0f, 300.0f, 1.0f, 0.0f, 0.0f, nullptr, nullptr); }
JOY_BUTTON BtnBack() { return FJapaneseContent() ? BTN_CROSS : BTN_TRIANGLE; }
}

const char* PchzShTrophies()
{
	static std::string s_label;
	s_label = trophies::page::Label();
	return s_label.c_str();
}

bool FShTrophyPageOpen() { return trophies::page::IsOpen(); }
void ShOpenTrophyPage() { trophies::page::Open(); }

void ShUpdateTrophyPage(JOY* pjoy)
{
	trophies::page::Input in;
	in.close = pjoy->IsPressed(BtnBack()) || pjoy->IsPressed(BTN_CIRCLE) || pjoy->IsPressed(BTN_START) || FMouseRightPressed();
	const int dy = pjoy->DySelectionJoy(g_clock.tReal);
	in.move = pjoy->IsPressed(BTN_L1) ? -6 : pjoy->IsPressed(BTN_R1) ? 6 : dy > 0 ? 1 : dy < 0 ? -1 : 0;
	in.pointer = MouseMenuCursor(&in.x, &in.y);
	in.moved = FMouseMenuMoved();
	in.clicked = FMouseLeftPressed();
	in.held = FMouseBindingHeld(MouseBindingFromButton(0));
	in.wheel = MouseWheelNotches();
	// (the finger on a phone: the picture's place in the window is centred, as the mouse's: mouseinput.cpp)
	const int dxWindow = static_cast<int>(g_gl.presentWidth) + 2 * static_cast<int>(g_gl.presentX), dyWindow = static_cast<int>(g_gl.presentHeight) + 2 * static_cast<int>(g_gl.presentY);
	if (const auto finger = cane::touch::TakePageFinger(dxWindow, dyWindow); finger.any)
	{
		in.pointer = true;
		in.x = finger.x - g_gl.presentX;
		in.y = finger.y - g_gl.presentY;
		in.moved = finger.moved;
		in.held = finger.held;
		in.clicked = finger.clicked;
	}
	const trophies::page::Did did = trophies::page::Update(std::min(g_clock.dtReal, 0.1f), in);
	for (int b = 0; b < BTN_MAX; ++b)   // (nothing else reaches the menu under the page)
		pjoy->SetHandled(static_cast<JOY_BUTTON>(b));
	if (did == trophies::page::Did::Closed)
		ConsumeMouseMenuClicks();
	if (did != trophies::page::Did::Nothing)
		PageSound();
}

void ShDrawTrophyPage()
{
	const trophies::page::Drawing* pdrawing = nullptr;
	if (trophies::page::IsOpen() && g_pfont != nullptr)
		pdrawing = trophies::page::Draw(static_cast<int>(g_gl.width), static_cast<int>(g_gl.height), FTouchPad());
	if (pdrawing == nullptr)
	{
		if (s_texPage != 0) glDeleteTextures(1, &s_texPage);
		s_texPage = 0;
		return;
	}
	ShowPicture(s_texPage, s_serialPage, pdrawing->rgba, pdrawing->width, pdrawing->height, pdrawing->serial);
	glBlotShader.Use();
	g_pfont->SetupDraw();
	BindBlotTexture(s_texPage);
	const trophies::page::Quad* psign = nullptr;
	for (const trophies::page::Quad& q : pdrawing->quads)
	{
		if (q.sign)
		{
			psign = &q;
			continue;
		}
		RenderGlyphQuad(q.x0, q.y0, q.x1 - q.x0, q.y1 - q.y0, q.u0, q.v1, q.u1, q.v0,
			glm::vec4(q.c[0] / 255.0f, q.c[1] / 255.0f, q.c[2] / 255.0f, q.c[3] / 255.0f));
	}
	if (psign == nullptr)
		return;
	// (the back button as the menus show it, for the device in use)
	CFontBrx* pfont = g_pfont;
	const float k = 1.1f * (psign->y1 - psign->y0) / std::max(1.0f, static_cast<float>(pfont->m_dyUnscaled));
	pfont->PushScaling(k, k);
	CRichText text(FJapaneseContent() ? "&2X&." : "&2T&.", pfont);
	glm::vec4 rgba(1.0f);
	CTextBox box;
	box.SetPos(psign->x0, psign->y0);
	box.SetSize(4.0f * (psign->x1 - psign->x0), 2.0f * (psign->y1 - psign->y0));
	box.SetTextColor(&rgba);
	box.SetHorizontalJust(JH_Left);
	box.SetVerticalJust(JV_Top);
	pfont->SetupDraw();
	text.Draw(&box, nullptr);
	pfont->PopScaling();
}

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
