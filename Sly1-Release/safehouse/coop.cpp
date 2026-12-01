// See coop.h. Local split-screen co-op for Sly 1 (CANE_SAFEHOUSE builds).
#include "coop.h"
#include "skipcut.h"
#include "debugmenu.h"
#include "../Input.h"
#include "../alo.h"
#include "../bis.h"
#include "../blot.h"
#include "../blotdec.h"
#include "../binoc.h"
#include "../brx.h"
#include "../chkpnt.h"
#include "../clock.h"
#include "../cm.h"
#include "../fmv.h"
#include "../font.h"
#include "../game.h"
#include "../gl.h"
#include "../glshaders.h"
#include "../gui_layout.h"
#include "../jt.h"
#include "../po.h"
#include "../prompt.h"
#include "../pzo.h"
#include "../ctr.h"
#include "../stepguard.h"
#include "../sw.h"
#include "../transition.h"
#include "../tn.h"
#include "../stepzap.h"
#include "../coin.h"
#include "../ui.h"
#include "../wipe.h"
#include "../render.h"
#include "../tv.h"
#include <safehouse/coop.h>
#include <safehouse/coop_glfw.h>
#include <safehouse/coop_menu.h>
#include <safehouse/platform.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

extern bool g_fDeveloperDebugMode;   // main.cpp

bool g_fShCoopNoKeys = false;

namespace
{
constexpr int kMax = cane::coop::kMaxPlayers;

struct PLAYER
{
	JT* pjt = nullptr;            // the player's Sly (player 1: the level's own, g_pjt)
	PO* ppo = nullptr;            // what the player controls (players 2..N: their Sly, or a vault they opened)
	JOY joy;                      // players 2..N: their device's input (player 1: g_joy)
	std::vector<unsigned char> abCm;   // players 2..N: their camera (the CM's own fields)
	bool fCm = false;
	int ccharm = 0;               // players 2..N: their charms (health)
	bool fPlaced = false;         // beside player 1 since the split came up
	bool fHidden = false;
	bool fStartPrev = false;
	// the player's own debug menu (players 2..N): the shared Co-Op rows (platform/coop_menu.h), their pad drives it
	bool fMenu = false;
	cane::debugmenu::Menu menu;
	uint32_t grfPrev = 0;
};

PLAYER s_aplayer[kMax];

// The camera tunnels' per-player state (a tunnel tracks one player: whom it follows, in or out, since when)
struct TNSTATE { PO* ppo = nullptr; TNS tns = TNS_Out; float tTns = 0.0f; float sClosest = 0.0f; float radFOVPrev = 0.0f; };
std::unordered_map<TN*, TNSTATE> s_amptnstate[kMax];   // (players 2..N; [0]: player 1's, aside while another's is in)

template <class T, class F>
void ForEachCid(CID cid, F f)
{
	if (g_psw == nullptr) return;
	for (LO* plo = g_psw->aploCidHead[cid]; plo != nullptr; plo = plo->ploCidNext)
		f(reinterpret_cast<T*>(plo));
}

void SwapTunnels(int k, bool fEnter)
{
	ForEachCid<TN>(CID_TN, [&](TN* ptn) {
		auto get = [ptn]() { return TNSTATE{ ptn->ppo, ptn->tns, ptn->tTns, ptn->sClosest, ptn->radFOVPrev }; };
		auto set = [ptn](const TNSTATE& st) { ptn->ppo = st.ppo; ptn->tns = st.tns; ptn->tTns = st.tTns; ptn->sClosest = st.sClosest; ptn->radFOVPrev = st.radFOVPrev; };
		if (fEnter)
		{
			s_amptnstate[0][ptn] = get();
			auto it = s_amptnstate[k].find(ptn);
			TNSTATE st;
			if (it != s_amptnstate[k].end()) st = it->second;
			else st.radFOVPrev = ptn->radFOVPrev;
			set(st);
		}
		else
		{
			s_amptnstate[k][ptn] = get();
			set(s_amptnstate[0][ptn]);
		}
	});
}
cane::coop::Settings s_settings;
cane::coop::Seats s_seats;
cane::coop::DevicePoller s_poller;
int s_cextraLoaded = 0;       // the extra Slys of this level
// the ears (each player's Sly) and cameras this frame, for the sound (ShCoopUpdateCameras)
struct EAR { glm::vec3 pos, posCam, vRight; };
std::array<EAR, kMax> s_aear{};
int s_cear = 0;
std::unordered_map<const void*, int> s_mpnear;    // (each object's nearest player, sticky)
std::unordered_map<const void*, int> s_mpowner;   // (each collected prize's collector)
std::vector<LO*> s_aploProxySource;   // the world's proxy sources by index (the level being read)
bool s_fReadingExtra = false;         // an extra Sly's record is being read
int s_icur = 0;               // the context in (0: player 1's, the game's own)
bool s_fSplitPrev = false;
bool s_fInit = false;
bool s_fReload = false;        // (the level reloads at its checkpoint: more players than Slys)
bool s_fLog = false;           // (SAFEHOUSE_COOP log)
std::string s_strNote;         // a short note shown over the split (joined, left, ...)
double s_tNote = -100.0;

// the context swap
JOY s_joySave;
JT* s_pjtSave = nullptr;
int s_ccharmSave = 0;
std::vector<unsigned char> s_abCmSave;

// A camera's own state: the CM's fields after its LO part (the world lists and the shared pointers stay the object's)
unsigned char* PbCm(CM* pcm) { return reinterpret_cast<unsigned char*>(&pcm->matWorldToClip); }
size_t CbCm() { return sizeof(CM) - size_t(PbCm(g_pcm) - reinterpret_cast<unsigned char*>(g_pcm)); }

void Note(const std::string& s)
{
	s_strNote = s;
	s_tNote = glfwGetTime();
	std::printf("coop: %s\n", s.c_str());
	std::fflush(stdout);
}

bool FOn() { return s_settings.players > 1; }
int Cplayers() { return std::clamp(s_settings.players, 1, kMax); }
// players with a Sly in this level
int CplayersLive() { return std::min(Cplayers(), 1 + s_cextraLoaded); }

void Enter(int k)
{
	if (k <= 0 || s_icur != 0 || g_pcm == nullptr || g_pgsCur == nullptr) return;
	PLAYER& p = s_aplayer[k];
	s_joySave = g_joy;
	s_pjtSave = g_pjt;
	s_ccharmSave = g_pgsCur->ccharm;
	s_abCmSave.resize(CbCm());
	std::memcpy(s_abCmSave.data(), PbCm(g_pcm), CbCm());
	g_joy = p.joy;
	g_pjt = p.pjt;
	g_pgsCur->ccharm = p.ccharm;
	const bool fNewCamera = !(p.fCm && p.abCm.size() == CbCm());
	if (!fNewCamera) std::memcpy(PbCm(g_pcm), p.abCm.data(), CbCm());
	SwapTunnels(k, true);
	s_icur = k;
	if (fNewCamera)
	{
		// (a new camera: player 1's, looking after this player's Sly, without player 1's tunnels)
		for (int i = 0; i < g_pcm->ccpr; ++i)
			if (g_pcm->acpr[i].psoFocus == static_cast<SO*>(s_pjtSave)) g_pcm->acpr[i].psoFocus = p.pjt;
		for (int cpp = CPP_Tunnel_Pri0; cpp <= CPP_Tunnel_Pri3; ++cpp)
			RevokeCmPolicy(g_pcm, static_cast<GRFRCP>(1), static_cast<CPP>(cpp), nullptr, nullptr, nullptr);
		g_pcm->psoFocusPrev = nullptr;
		g_pcm->cpaloFade = 0;
		CutCm(g_pcm);
	}
}

void Leave()
{
	if (s_icur == 0) return;
	PLAYER& p = s_aplayer[s_icur];
	SwapTunnels(s_icur, false);
	p.joy = g_joy;
	p.ccharm = g_pgsCur->ccharm;
	p.abCm.resize(CbCm());
	std::memcpy(p.abCm.data(), PbCm(g_pcm), CbCm());
	p.fCm = true;
	g_joy = s_joySave;
	g_pjt = s_pjtSave;
	g_pgsCur->ccharm = s_ccharmSave;
	std::memcpy(PbCm(g_pcm), s_abCmSave.data(), CbCm());
	s_icur = 0;
}

struct SCOPE
{
	bool fIn = false;
	explicit SCOPE(int k) { if (k > 0 && s_icur == 0) { Enter(k); fIn = s_icur == k; } }
	~SCOPE() { if (fIn) Leave(); }
};

JT* PjtPlayer(int k) { return k == 0 ? (s_icur == 0 ? g_pjt : s_pjtSave) : s_aplayer[k].pjt; }

glm::mat3 MatHeading(float rad)
{
	const float c = std::cos(rad), s = std::sin(rad);
	return glm::mat3(glm::vec3(c, s, 0.0f), glm::vec3(-s, c, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
}

// Puts player k's Sly at pos (standing, still), its camera behind it.
void PlaceJt(int k, const glm::vec3& pos, float radHeading)
{
	JT* pjt = PjtPlayer(k);
	if (pjt == nullptr) return;
	SCOPE scope(k);
	glm::vec3 p = pos;
	pjt->pvtalo->pfnTranslateAloToPos(pjt, &p);
	glm::mat3 mat = MatHeading(radHeading);
	pjt->pvtalo->pfnRotateAloToMat(pjt, &mat);
	pjt->xf.v = glm::vec3(0.0f);
	pjt->xf.w = glm::vec3(0.0f);
	pjt->posWorldPrev = pjt->xf.posWorld;
	if (k > 0) SetJtJts(pjt, 0, -1);
	if (g_pcm != nullptr) CutCm(g_pcm);
}

// Player 1's trail: the places it stood or ran on lately (on the ground, a step apart), where the others are put when
// they come back after a cutscene or join (never inside a wall or over a drop: player 1 was just there)
std::vector<glm::vec3> s_aposTrail;
constexpr size_t kcposTrail = 24;

void NoteTrail(const JT* pjt)
{
	if (pjt == nullptr || (pjt->jts != 0 && pjt->jts != 1)) return;
	const glm::vec3 pos = pjt->xf.posWorld;
	if (!s_aposTrail.empty())
	{
		const float d = glm::length(pos - s_aposTrail.back());
		if (d < 70.0f) return;
		if (d > 1500.0f) s_aposTrail.clear();   // (a teleport: the old trail is elsewhere)
	}
	s_aposTrail.push_back(pos);
	if (s_aposTrail.size() > kcposTrail) s_aposTrail.erase(s_aposTrail.begin());
}

// Player k beside player j: on player 1's trail (a step or two behind it each), or just above player j
void PlaceBeside(int k, int j)
{
	JT* pjtTo = PjtPlayer(j);
	if (pjtTo == nullptr || k == j) return;
	const glm::vec3 fwd = pjtTo->xf.matWorld[0];
	// (no trail yet: a short step to the side or behind)
	const glm::vec3 right(fwd.y, -fwd.x, 0.0f);
	static const float s_adx[kMax] = { 0.0f, -70.0f, 70.0f, 0.0f };
	static const float s_ady[kMax] = { 0.0f, -20.0f, -20.0f, -90.0f };
	glm::vec3 pos = pjtTo->xf.posWorld + right * s_adx[k & 3] + glm::vec3(fwd.x, fwd.y, 0.0f) * s_ady[k & 3] + glm::vec3(0.0f, 0.0f, 30.0f);
	if (j == 0 && !s_aposTrail.empty())
	{
		// (the trail's newest places, skipping the one under player 1's feet: player 2 one step back, 3 two, ...)
		const int c = int(s_aposTrail.size());
		const int i = std::max(0, c - 1 - k);
		if (glm::length(s_aposTrail[size_t(i)] - pjtTo->xf.posWorld) < 600.0f)
			pos = s_aposTrail[size_t(i)] + glm::vec3(0.0f, 0.0f, 20.0f);
	}
	PlaceJt(k, pos, std::atan2(fwd.y, fwd.x));
}

// A player 2..N holding up a key (their Sly celebrating, shown in their view); 0: none
int IplayerCelebrating()
{
	for (int k = 1; k < CplayersLive(); ++k)
		if (s_aplayer[k].pjt != nullptr && !s_aplayer[k].fHidden && s_aplayer[k].pjt->jts == JTS_Celebrate) return k;
	return 0;
}

bool s_fP1Animated = false;   // (player 1's camera animated: kept from the last check made in player 1's context)

bool FSplitNow()
{
	// (the same answer in any player's context: player 1's own player, Sly and camera)
	JT* pjtP1 = s_icur == 0 ? g_pjt : s_pjtSave;
	if (!FOn() || s_cextraLoaded <= 0 || g_psw == nullptr || pjtP1 == nullptr || g_pcm == nullptr || g_pgsCur == nullptr) return false;
	PO* ppoP1 = g_ippoCur >= 0 && g_ippoCur < g_cppo ? g_appo[g_ippoCur] : nullptr;
	if (ppoP1 != static_cast<PO*>(pjtP1)) return false;             // (player 1 in a vehicle or a minigame)
	if (g_ui.uis != UIS_Playing) return false;                        // (the title, the menus)
	if (g_prompt.fActive || g_prompt.blots != BLOTS_Hidden) return false;
	if (g_transition.m_fPending != 0 || FCutscenePending() || FCutscenePlaying()) return false;
	if (g_binoc.pdialogPlaying != nullptr) return false;               // (a binocucom conversation)
	if (FShSkipCutFastForward()) return false;
	// (another player's own celebration, the key held up: it plays in their view, the letterbox with it)
	if (IplayerCelebrating() > 0) return true;
	if (g_psw->cLetterbox > 0) return false;                           // (a cutscene)
	// (an animated camera on player 1: a scripted scene without the letterbox)
	if (s_icur == 0) s_fP1Animated = g_pcm->ccpr > 0 && g_pcm->acpr[0].cpp == CPP_Animated;
	return !s_fP1Animated;
}

void SetHidden(int k, bool fHidden)
{
	PLAYER& p = s_aplayer[k];
	if (p.pjt == nullptr || p.fHidden == fHidden) return;
	p.fHidden = fHidden;
	SetAloHidden(p.pjt, fHidden ? 1 : 0);
}

// ------------------------------------------------------------ the device of each player
cane::coop::Device DeviceOfSeat(int k) { return s_seats.device(k); }
int SeatOfJoy(const JOY* pjoy)
{
	if (pjoy == &g_joy) return s_icur;
	for (int k = 1; k < kMax; ++k)
		if (pjoy == &s_aplayer[k].joy) return k;
	return -1;
}
int SeatOfKeyboard()
{
	for (int k = 1; k < Cplayers(); ++k)
		if (s_seats.device(k).kind == cane::coop::DeviceKind::KeyboardMouse) return k;
	return 0;
}
bool FPadTakenByOther(int jid, int seat)
{
	for (int k = 0; k < Cplayers(); ++k)
		if (k != seat && s_seats.device(k).kind == cane::coop::DeviceKind::Gamepad && s_seats.device(k).jid == jid) return true;
	return false;
}

void ParseTestAid()
{
	const char* pch = std::getenv("SAFEHOUSE_COOP");
	if (pch == nullptr || *pch == 0) return;
	std::string spec = pch;
	int players = 1;
	std::string seats;
	size_t i = 0;
	while (i <= spec.size())
	{
		size_t j = spec.find(';', i);
		if (j == std::string::npos) j = spec.size();
		const std::string item = spec.substr(i, j - i);
		if (item.rfind("players=", 0) == 0) players = std::atoi(item.c_str() + 8);
		else if (item.rfind("seats=", 0) == 0) seats = item.substr(6);
		else if (item == "log") s_fLog = true;
		i = j + 1;
	}
	s_settings.players = std::clamp(players, 1, kMax);
	s_seats.setPlayers(s_settings.players);
	if (seats.empty())
	{
		s_seats.assign(0, cane::coop::keyboardDevice());
		for (int k = 1; k < s_settings.players; ++k) s_seats.assign(k, cane::coop::gamepadDevice(k - 1));
	}
	else
	{
		int k = 0;
		size_t a = 0;
		while (a <= seats.size() && k < s_settings.players)
		{
			size_t b = seats.find(',', a);
			if (b == std::string::npos) b = seats.size();
			const std::string d = seats.substr(a, b - a);
			if (d == "k") s_seats.assign(k, cane::coop::keyboardDevice());
			else if (!d.empty() && d != "-") s_seats.assign(k, cane::coop::gamepadDevice(std::atoi(d.c_str())));
			++k;
			a = b + 1;
		}
	}
	std::printf("coop: test aid: %d players\n", s_settings.players);
	std::fflush(stdout);
}

// Player 1's device now: the pad last used, else the keyboard and mouse
cane::coop::Device DeviceOfPlayer1Now()
{
	const int jid = cane::input::tracker().jid();
	if (cane::input::tracker().lastWasGamepad() && jid >= 0)
	{
		const char* guid = glfwGetJoystickGUID(jid);
		return cane::coop::gamepadDevice(jid, guid != nullptr ? guid : "");
	}
	return cane::coop::keyboardDevice();
}

void SaveSettings()
{
	cane::coop::saveSettings(cane::userDirectory(), s_settings);
}

void InitOnce()
{
	if (s_fInit) return;
	s_fInit = true;
	// (Remember Across Restarts: the last session's choice; the devices are asked for again)
	s_settings = cane::coop::loadSettings(cane::userDirectory());
	s_seats.setPlayers(s_settings.players);
	ParseTestAid();
}

// ------------------------------------------------------------ the views (rendering)
struct VIEWRT
{
	GLuint fbo = 0, fbc = 0, rbo = 0, fboMSAA = 0, rboColorMSAA = 0, rboDepthStencilMSAA = 0;
	int w = 0, h = 0;
	bool fMsaa = false;
};
VIEWRT s_art[kMax];

struct GLSAVE
{
	GLuint fbo, fbc, rbo, fboMSAA, rboColorMSAA, rboDepthStencilMSAA, sceneFbo;
	int renderWidth, renderHeight, outputWidth, outputHeight, presentX, presentY, presentWidth, presentHeight;
	float width, height, uiScale, aspectRatio;
	glm::vec2 uiOrigin;
	glm::mat4 blotProjection;
	AspectMode aspectMode;
};

GLSAVE SaveGl()
{
	GLSAVE s;
	s.fbo = g_gl.fbo; s.fbc = g_gl.fbc; s.rbo = g_gl.rbo; s.fboMSAA = g_gl.fboMSAA; s.rboColorMSAA = g_gl.rboColorMSAA;
	s.rboDepthStencilMSAA = g_gl.rboDepthStencilMSAA; s.sceneFbo = g_sceneFbo;
	s.renderWidth = g_gl.renderWidth; s.renderHeight = g_gl.renderHeight; s.outputWidth = g_gl.outputWidth;
	s.outputHeight = g_gl.outputHeight; s.presentX = g_gl.presentX; s.presentY = g_gl.presentY;
	s.presentWidth = g_gl.presentWidth; s.presentHeight = g_gl.presentHeight;
	s.width = g_gl.width; s.height = g_gl.height; s.uiScale = g_gl.uiScale; s.aspectRatio = g_gl.aspectRatio;
	s.uiOrigin = g_gl.uiOrigin; s.blotProjection = g_gl.blotProjection; s.aspectMode = g_gl.aspectMode;
	return s;
}

void SetBlotProjection(const glm::mat4& mat)
{
	g_gl.blotProjection = mat;
	glBlotShader.Use();
	glUniformMatrix4fv(u_projectionLoc, 1, GL_FALSE, &mat[0][0]);
}

void RestoreGl(const GLSAVE& s)
{
	g_gl.fbo = s.fbo; g_gl.fbc = s.fbc; g_gl.rbo = s.rbo; g_gl.fboMSAA = s.fboMSAA; g_gl.rboColorMSAA = s.rboColorMSAA;
	g_gl.rboDepthStencilMSAA = s.rboDepthStencilMSAA; g_sceneFbo = s.sceneFbo;
	g_gl.renderWidth = s.renderWidth; g_gl.renderHeight = s.renderHeight; g_gl.outputWidth = s.outputWidth;
	g_gl.outputHeight = s.outputHeight; g_gl.presentX = s.presentX; g_gl.presentY = s.presentY;
	g_gl.presentWidth = s.presentWidth; g_gl.presentHeight = s.presentHeight;
	g_gl.width = s.width; g_gl.height = s.height; g_gl.uiScale = s.uiScale; g_gl.aspectRatio = s.aspectRatio;
	g_gl.uiOrigin = s.uiOrigin; g_gl.aspectMode = s.aspectMode;
	SetBlotProjection(s.blotProjection);
}

// The view's own targets, made or remade at its size (g_gl's resize code, the view's handles swapped in)
bool FEnsureTargets(VIEWRT& rt, int w, int h)
{
	if (rt.fbo != 0 && rt.w == w && rt.h == h && rt.fMsaa == g_fMsaa) return true;
	const GLSAVE save = SaveGl();
	g_gl.fbo = rt.fbo; g_gl.fbc = rt.fbc; g_gl.rbo = rt.rbo; g_gl.fboMSAA = rt.fboMSAA;
	g_gl.rboColorMSAA = rt.rboColorMSAA; g_gl.rboDepthStencilMSAA = rt.rboDepthStencilMSAA;
	const bool fOk = g_gl.ResizeFramebuffers(w, h);
	rt.fbo = g_gl.fbo; rt.fbc = g_gl.fbc; rt.rbo = g_gl.rbo; rt.fboMSAA = g_gl.fboMSAA;
	rt.rboColorMSAA = g_gl.rboColorMSAA; rt.rboDepthStencilMSAA = g_gl.rboDepthStencilMSAA;
	rt.w = g_gl.renderWidth; rt.h = g_gl.renderHeight; rt.fMsaa = g_fMsaa;
	RestoreGl(save);
	return fOk;
}

void FreeTargets()
{
	for (VIEWRT& rt : s_art)
	{
		if (rt.fbo) glDeleteFramebuffers(1, &rt.fbo);
		if (rt.fbc) glDeleteTextures(1, &rt.fbc);
		if (rt.rbo) glDeleteRenderbuffers(1, &rt.rbo);
		if (rt.fboMSAA) glDeleteFramebuffers(1, &rt.fboMSAA);
		if (rt.rboColorMSAA) glDeleteRenderbuffers(1, &rt.rboColorMSAA);
		if (rt.rboDepthStencilMSAA) glDeleteRenderbuffers(1, &rt.rboDepthStencilMSAA);
		rt = VIEWRT{};
	}
}

cane::coop::Layout LayoutNow()
{
	cane::coop::LayoutOptions o;
	o.fBar = s_settings.fSharedBar;
	return cane::coop::layoutViews(CplayersLive(), g_gl.presentWidth, g_gl.presentHeight, o);
}

// The view being drawn (FShCoopHideBlot, the markers): -1 none
int s_iview = -1;

// Game coordinates -> the view's pixels (y down); false behind the camera
bool FProject(const glm::vec3& pos, float w, float h, float* px, float* py, bool* pfBehind)
{
	const glm::vec4 clip = g_pcm->matWorldToClip * glm::vec4(pos, 1.0f);
	*pfBehind = clip.w <= 1.0f;
	const float wDiv = std::fabs(clip.w) < 1e-3f ? 1e-3f : std::fabs(clip.w);
	const float xNdc = clip.x / wDiv, yNdc = clip.y / wDiv;
	*px = (xNdc * 0.5f + 0.5f) * w;
	*py = (1.0f - (yNdc * 0.5f + 0.5f)) * h;
	return !*pfBehind && std::fabs(xNdc) <= 1.0f && std::fabs(yNdc) <= 1.0f;
}

glm::vec4 Rgba(int k, float a = 1.0f)
{
	const cane::coop::Colour c = cane::coop::playerColour(k);
	return glm::vec4(c.r, c.g, c.b, a);
}

// Text on the player's colour: white on the dark ones (blue, red), near black on the bright ones (green, gold)
glm::vec4 RgbaOn(int k)
{
	const cane::coop::Colour c = cane::coop::playerColour(k);
	return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b > 0.6f ? glm::vec4(0.06f, 0.06f, 0.08f, 1.0f) : glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
}

void Quad(float x0, float y0, float x1, float y1, const glm::vec4& rgba)
{
	glBlotShader.Use();
	if (g_pfont != nullptr) g_pfont->SetupDraw();
	BindBlotTexture(whiteTex);
	RenderGlyphQuad(x0, y0, x1 - x0, y1 - y0, 0.0f, 0.0f, 1.0f, 1.0f, rgba);
}

float DxStr(CFontBrx* pfont, const std::string& s, float scale)
{
	pfont->PushScaling(scale, scale);
	CRichText text(s.c_str(), pfont);
	const float dx = text.Dx();
	pfont->PopScaling();
	return dx;
}

void DrawStr(CFontBrx* pfont, const std::string& s, float x, float y, float scale, const glm::vec4& rgba, JH jh = JH_Left)
{
	if (pfont == nullptr) return;
	pfont->PushScaling(scale, scale);
	CRichText text(s.c_str(), pfont);
	CTextBox box;
	const float dx = text.Dx() + 4.0f;
	box.SetPos(jh == JH_Center ? x - dx * 0.5f : jh == JH_Right ? x - dx : x, y);
	box.SetSize(dx, float(pfont->m_dyUnscaled) * scale * 1.2f);
	glm::vec4 color = rgba;
	box.SetTextColor(&color);
	box.SetHorizontalJust(JH_Left);
	box.SetVerticalJust(JV_Top);
	glBlotShader.Use();
	pfont->SetupDraw();
	text.Draw(&box, nullptr);
	pfont->PopScaling();
}

// A small triangle pointing down (the marker over a teammate), drawn from quads
void Marker(float x, float y, float size, const glm::vec4& rgba)
{
	const int c = 6;
	for (int i = 0; i < c; ++i)
	{
		const float u0 = float(i) / float(c), u1 = float(i + 1) / float(c);
		const float half = size * (1.0f - u0) * 0.5f;
		Quad(x - half, y - size + size * u0, x + half, y - size + size * u1 + 0.5f, rgba);
	}
}

// A filled disc from horizontal strips (the coin, the charm beads)
void Disc(float x, float y, float r, const glm::vec4& rgba)
{
	const int c = std::max(6, int(r));
	for (int i = 0; i < c; ++i)
	{
		const float v0 = -1.0f + 2.0f * float(i) / float(c), v1 = -1.0f + 2.0f * float(i + 1) / float(c);
		const float vm = (v0 + v1) * 0.5f;
		const float half = r * std::sqrt(std::max(0.0f, 1.0f - vm * vm));
		Quad(x - half, y + r * v0, x + half, y + r * v1 + 0.5f, rgba);
	}
}

// A glyph of the HUD font when this level's font has it
bool FHudGlyph(CFontBrx* pfont, char ch) { return pfont != nullptr && pfont->PglyffFromCh(ch) != nullptr; }

// Player k's own HUD in their view: their tag, their charms, the teammates' markers and arrows
void DrawViewHud(int k, float w, float h)
{
	CFontBrx* pfont = g_pfont;
	if (pfont == nullptr) return;
	const float u = std::min(w / 640.0f, h / 492.8f);
	// the tag: "P2" in white on the player's colour, top left; the charms (gold beads) after it
	const std::string tag = "P" + std::to_string(k + 1);
	const float scaleTag = u * 0.5f;
	const float dxTag = DxStr(pfont, tag, scaleTag);
	const float dyTag = float(pfont->m_dyUnscaled) * scaleTag;
	const float x0 = 12.0f * u, y0 = 10.0f * u;
	const float x1 = x0 + dxTag + 16.0f * u, y1 = y0 + dyTag + 6.0f * u;
	Quad(x0 - 2.0f * u, y0 - 2.0f * u, x1 + 2.0f * u, y1 + 2.0f * u, glm::vec4(0.0f, 0.0f, 0.0f, 0.55f));
	Quad(x0, y0, x1, y1, Rgba(k, 0.92f));
	DrawStr(pfont, tag, x0 + 8.0f * u, y0 + 3.0f * u, scaleTag, RgbaOn(k));
	const int ccharm = g_pgsCur != nullptr ? g_pgsCur->ccharm : 0;
	const float r = dyTag * 0.32f;
	for (int i = 0; i < 2; ++i)
	{
		const float xc = x1 + 12.0f * u + r + float(i) * (r * 2.0f + 6.0f * u), yc = (y0 + y1) * 0.5f;
		Disc(xc, yc, r + 1.5f * u, glm::vec4(0.0f, 0.0f, 0.0f, 0.55f));
		Disc(xc, yc, r, i < ccharm ? glm::vec4(1.0f, 0.8f, 0.22f, 1.0f) : glm::vec4(0.25f, 0.25f, 0.28f, 0.8f));
		if (i < ccharm) Disc(xc - r * 0.3f, yc - r * 0.3f, r * 0.35f, glm::vec4(1.0f, 0.97f, 0.75f, 0.9f));
	}
	// a player still without a device: a blinking invitation in the middle of their view
	if (k > 0 && !s_seats.seated(k))
	{
		const float a = 0.55f + 0.45f * std::sin(float(glfwGetTime()) * 5.0f);
		const std::string str = "Player " + std::to_string(k + 1) + ": press any button";
		const float scale = u * 0.62f;
		const float dx = DxStr(pfont, str, scale), dy = float(pfont->m_dyUnscaled) * scale;
		Quad(w * 0.5f - dx * 0.5f - 14.0f * u, h * 0.42f - 8.0f * u, w * 0.5f + dx * 0.5f + 14.0f * u, h * 0.42f + dy + 8.0f * u, glm::vec4(0.0f, 0.0f, 0.0f, 0.6f));
		Quad(w * 0.5f - dx * 0.5f - 14.0f * u, h * 0.42f + dy + 8.0f * u, w * 0.5f + dx * 0.5f + 14.0f * u, h * 0.42f + dy + 11.0f * u, Rgba(k, a));
		DrawStr(pfont, str, w * 0.5f, h * 0.42f, scale, glm::vec4(1.0f, 1.0f, 1.0f, a), JH_Center);
	}
	// the teammates: a marker over each one in view, an arrow at the edge for one out of it
	if (!s_settings.fMarkers && !s_settings.fOffscreenArrows) return;
	for (int j = 0; j < CplayersLive(); ++j)
	{
		if (j == k) continue;
		JT* pjt = PjtPlayer(j);
		if (pjt == nullptr || (j > 0 && s_aplayer[j].fHidden)) continue;
		const glm::vec3 pos = pjt->xf.posWorld + glm::vec3(0.0f, 0.0f, 210.0f);
		float x = 0, y = 0;
		bool fBehind = false;
		if (FProject(pos, w, h, &x, &y, &fBehind))
		{
			if (s_settings.fMarkers)
			{
				Marker(x, y, 14.0f * u, glm::vec4(0.0f, 0.0f, 0.0f, 0.6f));
				Marker(x, y - 2.0f * u, 10.0f * u, Rgba(j));
				DrawStr(pfont, "P" + std::to_string(j + 1), x, y - 34.0f * u, u * 0.38f, Rgba(j), JH_Center);
			}
		}
		else if (s_settings.fOffscreenArrows)
		{
			const glm::vec4 clip = g_pcm->matWorldToClip * glm::vec4(pos, 1.0f);
			const float wDiv = std::fabs(clip.w) < 1e-3f ? 1e-3f : std::fabs(clip.w);
			cane::coop::EdgeArrow arrow;
			if (!cane::coop::edgeArrow(clip.x / wDiv, clip.y / wDiv, clip.w <= 1.0f, 0.08f, &arrow)) continue;
			const float xa = (arrow.x * 0.5f + 0.5f) * w, ya = (1.0f - (arrow.y * 0.5f + 0.5f)) * h;
			const float r = 13.0f * u;
			Quad(xa - r, ya - r, xa + r, ya + r, glm::vec4(0.0f, 0.0f, 0.0f, 0.55f));
			Quad(xa - r + 2.0f * u, ya - r + 2.0f * u, xa + r - 2.0f * u, ya + r - 2.0f * u, Rgba(j, 0.9f));
			// the direction: a small dot pushed toward the teammate
			const float dxa = std::sin(arrow.rad), dya = -std::cos(arrow.rad);
			Quad(xa + dxa * r * 1.25f - 3.0f * u, ya + dya * r * 1.25f - 3.0f * u, xa + dxa * r * 1.25f + 3.0f * u, ya + dya * r * 1.25f + 3.0f * u, Rgba(j));
			DrawStr(pfont, std::to_string(j + 1), xa, ya - r * 0.85f, u * 0.4f, RgbaOn(j), JH_Center);
		}
	}
}

std::vector<cane::debugmenu::Item> AitemMenu(int k)
{
	PLAYER& p = s_aplayer[k];
	std::vector<cane::debugmenu::Item> a = cane::coop::menuRows(ShCoopMenuHooks(k, [&p](const std::string& str) { p.menu.status(str, "coop"); }));
	cane::debugmenu::Item close;
	close.label = "Close";
	close.pfn = [&p] { p.fMenu = false; p.menu.close(0); };
	a.push_back(std::move(close));
	return a;
}

void DrawPlayerMenu(int k, float w, float h)
{
	PLAYER& p = s_aplayer[k];
	const cane::debugmenu::Page* ppage = p.menu.top();
	if (!p.fMenu || g_pfont == nullptr || ppage == nullptr) return;
	const float u = std::min(w / 640.0f, h / 492.8f);
	const std::vector<cane::debugmenu::Item> a = AitemMenu(k);
	const float scale = u * 0.5f, scaleValue = scale * 0.8f, dyRow = float(g_pfont->m_dyUnscaled) * scale * 1.18f;
	const std::string title = "Player " + std::to_string(k + 1) + ": Co-Op";
	float dx = DxStr(g_pfont, title, scale);
	for (const cane::debugmenu::Item& it : a)
		dx = std::max(dx, DxStr(g_pfont, it.label, scale) + (it.value.empty() ? 0.0f : DxStr(g_pfont, "   " + it.value, scaleValue)));
	const int crow = std::min<int>(cane::debugmenu::kRowsShown, int(a.size()) - ppage->itop);
	const float x0 = 14.0f * u, y0 = 44.0f * u;
	const float x1 = x0 + dx + 32.0f * u, y1 = y0 + dyRow * float(crow + 1) + 22.0f * u + (p.menu.fStatusShown() ? dyRow : 0.0f);
	Quad(x0, y0, x1, y1, glm::vec4(0.0f, 0.0f, 0.0f, 0.62f));
	Quad(x0, y0, x1, y0 + 3.0f * u, Rgba(k));
	DrawStr(g_pfont, title, x0 + 16.0f * u, y0 + 8.0f * u, scale, glm::vec4(0.6f, 0.6f, 0.6f, 1.0f));
	for (int r = 0; r < crow; ++r)
	{
		const int i = ppage->itop + r;
		const cane::debugmenu::Item& it = a[size_t(i)];
		const float y = y0 + 8.0f * u + dyRow * float(r + 1) + 4.0f * u;
		const bool fSel = i == ppage->isel;
		if (fSel) Quad(x0 + 4.0f * u, y - 2.0f * u, x1 - 4.0f * u, y + dyRow - 2.0f * u, glm::vec4(0.16f, 0.36f, 0.16f, 0.55f));
		const glm::vec4 rgba = it.fDim ? glm::vec4(0.32f, 0.38f, 0.32f, 1.0f) : fSel ? glm::vec4(0.55f, 0.85f, 0.55f, 1.0f) : glm::vec4(0.26f, 0.62f, 0.26f, 1.0f);
		DrawStr(g_pfont, it.label, x0 + 16.0f * u, y, scale, rgba);
		if (!it.value.empty())
			DrawStr(g_pfont, "   " + it.value, x0 + 16.0f * u + DxStr(g_pfont, it.label, scale), y + float(g_pfont->m_dyUnscaled) * (scale - scaleValue) * 0.7f,
				scaleValue, glm::vec4(0.45f, 0.53f, 0.45f, 1.0f));
	}
	if (p.menu.fStatusShown())
		DrawStr(g_pfont, p.menu.strStatus, x0 + 16.0f * u, y1 - dyRow - 4.0f * u, scale * 0.76f, glm::vec4(0.6f, 0.6f, 0.6f, 1.0f));
}

// The shared bar: the lives, the coins, the clue bottles and the keys in the game's own HUD font (its icons where the
// level's font has them), on a dark band edged with the players' colours. Three players on a 2 x 2 grid: the spare
// cell is a team panel with the same counters, larger.
void DrawSharedBar(const cane::coop::Layout& l)
{
	if (l.bar.empty() && l.spare.empty()) return;
	CFontBrx* pfontHud = FFontLoaded(2) ? PfontFromFont(2) : g_pfont;
	CFontBrx* pfontText = g_pfont;
	if (pfontHud == nullptr || pfontText == nullptr || g_pgsCur == nullptr) return;
	const bool fSpare = !l.spare.empty();
	const cane::coop::Rect r = fSpare ? l.spare : l.bar;
	const float x0 = float(r.x), y0 = float(r.y), x1 = float(r.x + r.w), y1 = float(r.y + r.h);
	Quad(x0, y0, x1, y1, glm::vec4(0.035f, 0.045f, 0.085f, 1.0f));
	const int c = CplayersLive();
	const float stripe = std::max(2.0f, std::min(float(r.h), float(l.bar.empty() ? r.h : l.bar.h)) * 0.08f);
	for (int k = 0; k < c; ++k)
	{
		const float xa = x0 + (x1 - x0) * float(k) / float(c), xb = x0 + (x1 - x0) * float(k + 1) / float(c);
		Quad(xa, y0, xb, y0 + stripe, Rgba(k, 0.95f));
		Quad(xa, y1 - stripe, xb, y1, Rgba(k, 0.95f));
	}
	if (fSpare && !l.bar.empty())
	{
		// (the bar between the rows too, plain)
		Quad(float(l.bar.x), float(l.bar.y), float(l.bar.x + l.bar.w), float(l.bar.y + l.bar.h), glm::vec4(0.035f, 0.045f, 0.085f, 1.0f));
	}
	// the items: an icon (the HUD font's glyph, or a drawn coin / a word) and the number
	// (each counter's own font: the HUD's icons as the game draws them)
	struct ITEM { char chIcon; const char* pchzWord; std::string str; bool fCoin; CFontBrx* pfontIcon; };
	auto fontOf = [pfontHud](CFontBrx* pfont) { return pfont != nullptr ? pfont : pfontHud; };
	std::vector<ITEM> aitem;
	char ach[64];
	std::snprintf(ach, sizeof ach, "%d", std::max(0, g_pgsCur->clife));
	aitem.push_back({ 'L', "LIVES", ach, false, fontOf(g_lifectr.pfont) });
	if (g_psw != nullptr && g_psw->fDprizeEnabled)
	{
		std::snprintf(ach, sizeof ach, "%d", g_pgsCur->ccoin);
		aitem.push_back({ 'C', "COINS", ach, true, fontOf(g_coinctr.pfont) });
	}
	if (g_psw != nullptr && g_plsCur != nullptr && g_psw->cclueAll > 0)
	{
		const int n = g_plsCur->abitClue.m_cbitSet, total = g_psw->cclueAll;
		std::snprintf(ach, sizeof ach, "%d/%d", n, total);
		aitem.push_back({ n >= total ? '!' : '?', "BOTTLES", ach, false, fontOf(g_cluectr.pfont) });
	}
	if (g_pwsCur != nullptr && static_cast<unsigned int>(g_pgsCur->gameWorldCur + GAMEWORLD_Nil) < 4)
	{
		std::snprintf(ach, sizeof ach, "%d", g_pwsCur->ckey);
		aitem.push_back({ 'K', "KEYS", ach, false, fontOf(g_keyctr.pfont) });
	}
	const float dyHud = float(pfontHud->m_dyUnscaled);
	const float hBand = fSpare ? float(r.h) * 0.16f : float(r.h) - stripe * 2.0f;
	const float scale = hBand * 0.9f / std::max(1.0f, dyHud);
	const float dyText = float(pfontText->m_dyUnscaled);
	const float scaleWord = hBand * 0.55f / std::max(1.0f, dyText);
	auto dxItem = [&](const ITEM& it) {
		float dx = DxStr(pfontHud, it.str, scale);
		if (it.chIcon && FHudGlyph(it.pfontIcon, it.chIcon)) dx += DxStr(it.pfontIcon, std::string(1, it.chIcon), scale) + hBand * 0.1f;
		else if (it.fCoin) dx += hBand * 0.95f;
		else dx += DxStr(pfontText, it.pchzWord, scaleWord) + hBand * 0.25f;
		return dx;
	};
	auto drawItem = [&](const ITEM& it, float x, float yMid) {
		const float yHud = yMid - dyHud * scale * 0.5f;
		if (it.chIcon && FHudGlyph(it.pfontIcon, it.chIcon))
		{
			const std::string icon(1, it.chIcon);
			DrawStr(it.pfontIcon, icon, x, yHud, scale, glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
			x += DxStr(it.pfontIcon, icon, scale) + hBand * 0.1f;
		}
		else if (it.fCoin)
		{
			const float rc = hBand * 0.36f;
			Disc(x + rc, yMid, rc + 1.0f, glm::vec4(0.45f, 0.3f, 0.02f, 1.0f));
			Disc(x + rc, yMid, rc * 0.86f, glm::vec4(1.0f, 0.78f, 0.18f, 1.0f));
			Disc(x + rc * 0.8f, yMid - rc * 0.25f, rc * 0.3f, glm::vec4(1.0f, 0.95f, 0.65f, 0.9f));
			x += hBand * 0.95f;
		}

		else
		{
			DrawStr(pfontText, it.pchzWord, x, yMid - dyText * scaleWord * 0.5f, scaleWord, glm::vec4(0.62f, 0.66f, 0.78f, 1.0f));
			x += DxStr(pfontText, it.pchzWord, scaleWord) + hBand * 0.25f;
		}
		DrawStr(pfontHud, it.str, x, yHud, scale, glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
	};
	if (fSpare)
	{
		// the team panel: the title, then the counters stacked
		const float scaleTitle = hBand * 0.55f / std::max(1.0f, dyText);
		DrawStr(pfontText, "TEAM", (x0 + x1) * 0.5f, y0 + stripe + hBand * 0.35f, scaleTitle, glm::vec4(0.62f, 0.66f, 0.78f, 1.0f), JH_Center);
		float yMid = y0 + stripe + hBand * 1.9f;
		for (const ITEM& it : aitem)
		{
			drawItem(it, (x0 + x1) * 0.5f - dxItem(it) * 0.5f, yMid);
			yMid += hBand * 1.25f;
		}
		return;
	}
	const float gap = hBand * 1.4f;
	float dxAll = -gap;
	for (const ITEM& it : aitem) dxAll += dxItem(it) + gap;
	float x = (x0 + x1 - dxAll) * 0.5f;
	for (const ITEM& it : aitem)
	{
		drawItem(it, x, (y0 + y1) * 0.5f);
		x += dxItem(it) + gap;
	}
}

void TeleportTo(int k, int j)
{
	if (j < 0 || j >= CplayersLive() || k < 0 || k >= CplayersLive() || k == j) return;
	PlaceBeside(k, j);
	Note("player " + std::to_string(k + 1) + " teleported to player " + std::to_string(j + 1));
}

// A player's own menu keys (players 2..N): R1 + Select opens and closes it; the d-pad / stick move, Cross picks,
// Circle backs (the menu then has the pad: their Sly stands)
void UpdatePlayerMenu(int k)
{
	PLAYER& p = s_aplayer[k];
	JOY& joy = p.joy;
	uint32_t grf = 0;
	for (int b = 0; b < BTN_MAX && b < 32; ++b)
		if (joy.current[static_cast<JOY_BUTTON>(b)]) grf |= 1u << b;
	const uint32_t grfPressed = grf & ~p.grfPrev;
	p.grfPrev = grf;
	auto pressed = [&](JOY_BUTTON b) { return (grfPressed & (1u << b)) != 0; };
	auto held = [&](JOY_BUTTON b) { return (grf & (1u << b)) != 0; };
	const bool fCombo = held(BTN_R1) && held(BTN_SELECT) && (pressed(BTN_R1) || pressed(BTN_SELECT));
	if (!p.fMenu)
	{
		const uint32_t grfGate = p.menu.gate(grf);
		if (fCombo && g_fDeveloperDebugMode && FSplitNow())
		{
			p.fMenu = true;
			p.menu.open();
			p.menu.push(0);
		}
		else if (grfGate != grf)
		{
			// (the buttons that closed the menu reach the game only once released)
			for (int b = 0; b < BTN_MAX && b < 32; ++b)
				if ((grf & ~grfGate) & (1u << b)) joy.current[static_cast<JOY_BUTTON>(b)] = false;
			return;
		}
		else
			return;
	}
	else if (fCombo)
	{
		p.fMenu = false;
		p.menu.close(grf);
	}
	else
	{
		cane::debugmenu::NavInput in;
		in.dirUpDown = held(BTN_UP) || joy.y > 0.5f ? -1 : held(BTN_DOWN) || joy.y < -0.5f ? 1 : 0;
		in.dirLeftRight = held(BTN_LEFT) || joy.x < -0.5f ? -1 : held(BTN_RIGHT) || joy.x > 0.5f ? 1 : 0;
		in.fLeftPressed = pressed(BTN_LEFT);
		in.fRightPressed = pressed(BTN_RIGHT);
		in.fSelect = pressed(BTN_CROSS);
		in.fBack = pressed(BTN_CIRCLE) || pressed(BTN_TRIANGLE) || pressed(BTN_START);
		p.menu.tick(g_clock.dtReal);
		p.menu.navigate(AitemMenu(k), in, g_clock.dtReal, grf);
		if (!p.menu.fOpen) p.fMenu = false;
	}
	for (int b = 0; b < BTN_MAX; ++b)
		joy.current[static_cast<JOY_BUTTON>(b)] = joy.previous[static_cast<JOY_BUTTON>(b)] = false;
	joy.x = joy.y = joy.x2 = joy.y2 = joy.uDeflect = joy.uDeflect2 = 0.0f;
}
} // namespace

// ============================================================ the hooks

int CplayerShCoop()
{
	InitOnce();
	return Cplayers();
}

bool FShCoopSplit() { return FSplitNow(); }

int IplayerShCoopFromSo(const SO* pso)
{
	if (pso == nullptr) return -1;
	for (int k = 0; k < CplayersLive(); ++k)
		if (static_cast<const SO*>(PjtPlayer(k)) == pso) return k;
	return -1;
}

void ShCoopLoadExtraJts(SW* psw, JT* pjtFirst, int oid, CBinaryInputStream* pbis, unsigned long ibStart, int cpslStart)
{
	InitOnce();
	for (PLAYER& p : s_aplayer)
	{
		p.pjt = nullptr, p.ppo = nullptr, p.fCm = false, p.fPlaced = false, p.fHidden = false;
		if (p.fMenu) p.menu.close(0);
		p.fMenu = false;
	}
	s_cextraLoaded = 0;
	s_aplayer[0].pjt = pjtFirst;
	if (!FOn()) return;
	const size_t ibEnd = pbis->GetOffset();
	for (int k = 1; k < Cplayers(); ++k)
	{
		pbis->Seek(ibStart);
		// (the record's proxy sources: the level's own aside, this Sly's read into the same slots)
		const int cpslEnd = psw->cpsl;
		std::vector<PSL> apslLevel(psw->apsl + cpslStart, psw->apsl + cpslEnd);
		for (int i = cpslStart; i < cpslEnd; ++i) psw->apsl[i] = PSL{};
		psw->cpsl = cpslStart;
		LO* plo = PloNew(CID_JT, psw, nullptr, static_cast<OID>(oid), -1);
		const std::vector<LO*> aploSourceLevel = s_aploProxySource;
		s_fReadingExtra = true;
		plo->pvtlo->pfnLoadLoFromBrx(plo, pbis);
		s_fReadingExtra = false;
		s_aploProxySource = aploSourceLevel;
		const int cpslExtra = psw->cpsl;
		for (int i = cpslStart; i < cpslEnd; ++i) psw->apsl[i] = apslLevel[size_t(i - cpslStart)];
		for (int i = cpslEnd; i < cpslExtra; ++i) psw->apsl[i] = PSL{};
		psw->cpsl = cpslEnd;
		if (cpslExtra != cpslEnd)
			std::printf("coop: player %d's Sly made %d proxy sources, the level's %d\n", k + 1, cpslExtra - cpslStart, cpslEnd - cpslStart);
		if (pbis->GetOffset() != ibEnd)
		{
			std::printf("coop: player %d's Sly read %zu bytes, the level's %zu: not used\n", k + 1,
				size_t(pbis->GetOffset() - ibStart), size_t(ibEnd - ibStart));
			break;
		}
		PLAYER& p = s_aplayer[k];
		p.pjt = static_cast<JT*>(plo);
		p.ppo = p.pjt;
		p.ccharm = g_pgsCur != nullptr ? g_pgsCur->ccharm : 0;
		++s_cextraLoaded;
	}
	pbis->Seek(ibEnd);
	g_pjt = pjtFirst;
	std::printf("coop: %d extra Sly(s) loaded\n", s_cextraLoaded);
	s_fP1Animated = false;
	std::fflush(stdout);
}

void ShCoopNoteProxySource(int ipsl, LO* ploSource)
{
	if (ipsl < 0) return;
	if (ipsl == 0 && !s_fReadingExtra) s_aploProxySource.clear();   // (a new world)
	if (size_t(ipsl) >= s_aploProxySource.size()) s_aploProxySource.resize(size_t(ipsl) + 1, nullptr);
	s_aploProxySource[size_t(ipsl)] = ploSource;
}

LO* PloShCoopProxySource(SW* psw, int ipsl)
{
	if (!s_fReadingExtra || ipsl < 0 || size_t(ipsl) >= s_aploProxySource.size() || s_aploProxySource[size_t(ipsl)] == nullptr)
		return nullptr;
	return PloCloneLo(s_aploProxySource[size_t(ipsl)], psw, nullptr);
}

PO* PpoShCoopOverride()
{
	return s_icur > 0 ? s_aplayer[s_icur].ppo : nullptr;
}

bool FShCoopSwitchToPo(PO* ppo)
{
	if (s_icur <= 0) return false;
	PLAYER& p = s_aplayer[s_icur];
	PO* ppoOld = p.ppo;
	PO* ppoNew = ppo != nullptr ? ppo : p.pjt;
	if (ppoNew == ppoOld) return true;
	if (ppoOld != nullptr)
	{
		ppoOld->fActive = 0;
		ppoOld->pvtpo->pfnOnPoActive(ppoOld, 0, ppoNew);
	}
	p.ppo = ppoNew;
	ppoNew->fActive = 1;
	ppoNew->pvtpo->pfnOnPoActive(ppoNew, 1, ppoOld);
	return true;
}

bool FShCoopExtraPo(const PO* ppo)
{
	if (ppo == nullptr) return false;
	for (int k = 1; k < kMax; ++k)
		if (static_cast<const PO*>(s_aplayer[k].pjt) == ppo) return true;
	return false;
}

bool FShCoopKeyboard(const JOY* pjoy)
{
	if (!FOn()) return true;
	const int seat = SeatOfJoy(pjoy);
	return seat >= 0 && seat == SeatOfKeyboard();
}

int JidShCoopPad(const JOY* pjoy)
{
	if (!FOn()) return -1;
	const int seat = SeatOfJoy(pjoy);
	if (seat < 0) return -2;
	const cane::coop::Device d = s_seats.device(seat);
	if (d.kind == cane::coop::DeviceKind::Gamepad) return d.jid;
	if (seat > 0) return -2;
	return -1;
}

bool FShCoopPadAllowed(const JOY* pjoy, int jid)
{
	if (!FOn()) return true;
	const int seat = SeatOfJoy(pjoy);
	const int jidOwn = JidShCoopPad(pjoy);
	if (jidOwn == -2) return false;
	if (jidOwn >= 0) return jid == jidOwn;
	return !FPadTakenByOther(jid, seat);
}

bool FShCoopMouseCamera()
{
	if (!FOn()) return true;
	return s_icur == SeatOfKeyboard();
}

void ShCoopUpdateInput(GLFWwindow* window)
{
	InitOnce();
	if (!FOn()) return;
	// the joining: a device that presses a button takes the first seat still waiting
	const std::vector<cane::coop::Device> apressed = s_poller.poll(window);
	for (int jid : s_poller.takeGone())
	{
		const int seat = s_seats.seatOf(cane::coop::gamepadDevice(jid));
		s_seats.disconnected(jid);
		if (seat > 0) Note("player " + std::to_string(seat + 1) + "'s controller went away: press a button to come back");
	}
	if (FOn())
		for (const cane::coop::Device& d : apressed)
		{
			if (s_seats.waiting() < 0) break;
			const int seat = s_seats.offer(d);
			if (seat > 0) Note("player " + std::to_string(seat + 1) + " joined: " + cane::coop::deviceName(d));
		}
	if (!FOn()) return;
	if (s_fReload && !FShDebugHasInput() && g_psw != nullptr && g_transition.m_fPending == 0 && g_wipe.wipes == WIPES_Idle)
	{
		s_fReload = false;
		if (Cplayers() - 1 > s_cextraLoaded && g_ui.uis == UIS_Playing)
		{
			Note("the level reloads at its checkpoint with " + std::to_string(Cplayers()) + " players");
			ReturnChkmgrToCheckpoint(&g_chkmgr);
		}
	}
	// the other players' pads
	for (int k = 1; k < Cplayers(); ++k)
	{
		PLAYER& p = s_aplayer[k];
		if (!s_seats.seated(k))
		{
			p.joy.current.fill(false);
			p.joy.previous.fill(false);
			p.joy.x = p.joy.y = p.joy.x2 = p.joy.y2 = p.joy.uDeflect = p.joy.uDeflect2 = 0.0f;
			continue;
		}
		p.joy.Update(window);
		// their own menu (R1 + Select) first: it may take the pad
		UpdatePlayerMenu(k);
		// any player pauses all: their Start opens the game's pause menu (player 1's menus from there)
		const bool fStart = p.joy.current[BTN_START];
		if (fStart && !p.fStartPrev && !p.fMenu && FSplitNow())
			g_joy.current[BTN_START] = true;
		p.fStartPrev = fStart;
		// (the binocucom is player 1's: R1 does nothing for the others)
		p.joy.current[BTN_R1] = p.joy.previous[BTN_R1] = false;
	}
}

void ShCoopUpdatePlayers(SW* psw, float dt)
{
	if (!FSplitNow())
		return;
	(void)psw;
	// player 1 moved far in one step (a warp, a checkpoint): the others come along
	static glm::vec3 s_posP1Prev(0.0f);
	if (g_pjt != nullptr)
	{
		if (glm::length(g_pjt->xf.posWorld - s_posP1Prev) > 1500.0f)
		{
			s_aposTrail.clear();
			for (int k = 1; k < kMax; ++k) s_aplayer[k].fPlaced = false;
		}
		s_posP1Prev = g_pjt->xf.posWorld;
		NoteTrail(g_pjt);
	}
	for (int k = 1; k < CplayersLive(); ++k)
	{
		PLAYER& p = s_aplayer[k];
		if (p.pjt == nullptr) continue;
		if (!p.fPlaced)
		{
			SetHidden(k, false);
			PlaceBeside(k, 0);
			p.fPlaced = true;
		}
		SCOPE scope(k);
		PO* ppo = p.ppo != nullptr ? p.ppo : p.pjt;
		if (!ppo->fActive) ppo->fActive = 1;
		if (ppo->pvtpo->pfnUpdatePoActive != nullptr)
			ppo->pvtpo->pfnUpdatePoActive(ppo, (g_grfjoyt & 2) ? &g_joy : &g_joyZero, dt);
		// the camera tunnels this player is in (each tunnel's state is the player's own while in its context)
		ForEachCid<TN>(CID_TN, [](TN* ptn) {
			if (ptn->tnsOverride != TNS_Out && ptn != s_aplayer[0].pjt->ptnHideDynamic) UpdateTnCallback(ptn, MSGID_callback, nullptr);
		});
	}
}

void ShCoopUpdateCameras(float dt)
{
	// (the test aid's log: every player's place, state and camera twice a second)
	static int s_cframeLog = 0;
	if (s_fLog && ++s_cframeLog % 30 == 0 && g_psw != nullptr)
	{
		std::printf("coop: split=%d", FSplitNow() ? 1 : 0);
		for (int k = 0; k < CplayersLive(); ++k)
		{
			const JT* pjt = PjtPlayer(k);
			if (pjt == nullptr) continue;
			glm::vec3 posCm = g_pcm->pos;
			if (k > 0 && s_aplayer[k].fCm) std::memcpy(&posCm, s_aplayer[k].abCm.data() + (reinterpret_cast<const char*>(&g_pcm->pos) - reinterpret_cast<const char*>(PbCm(g_pcm))), sizeof posCm);
			std::printf("  P%d %.0f,%.0f,%.0f jts=%d/%d cm=%.0f,%.0f,%.0f%s", k + 1, pjt->xf.posWorld.x, pjt->xf.posWorld.y, pjt->xf.posWorld.z,
				pjt->jts, pjt->jtbs, posCm.x, posCm.y, posCm.z, k > 0 && s_aplayer[k].fHidden ? " hidden" : "");
		}
		std::printf("\n");
		std::fflush(stdout);
	}
	const bool fSplit = FSplitNow();
	if (fSplit != s_fSplitPrev)
	{
		// the split comes up: the others beside player 1 again; it goes: they hide
		for (int k = 1; k < kMax; ++k)
		{
			if (s_aplayer[k].pjt == nullptr) continue;
			if (fSplit) s_aplayer[k].fPlaced = false;
			else
			{
				SetHidden(k, true);
				if (s_aplayer[k].fMenu) s_aplayer[k].menu.close(0);
				s_aplayer[k].fMenu = false;
			}
		}
		s_fSplitPrev = fSplit;
	}
	int cear = 0;
	s_cear = 0;
	if (!fSplit) return;
	if (PO* ppo = PpoCur()) s_aear[size_t(cear++)] = { ppo->xf.posWorld, g_pcm->pos, g_pcm->mat[1] };
	for (int k = 1; k < CplayersLive(); ++k)
	{
		if (s_aplayer[k].pjt == nullptr) continue;
		SCOPE scope(k);
		UpdateCmLast(g_pcm, 1, dt);
		if (PO* ppo = PpoCur()) s_aear[size_t(cear++)] = { ppo->xf.posWorld, g_pcm->pos, g_pcm->mat[1] };
	}
	s_cear = cear;
}

bool FShCoopRenderViews()
{
	if (!FSplitNow()) return false;
	const cane::coop::Layout l = LayoutNow();
	const GLSAVE save = SaveGl();
	const float rScale = std::clamp(s_settings.viewScalePercent, 50, 100) * 0.01f * (g_resolutionScalePercent != 100 ? g_resolutionScalePercent * 0.01f : 1.0f);
	for (int k = 0; k < l.cviews; ++k)
	{
		const cane::coop::Rect& r = l.aview[size_t(k)];
		const int w = std::max(1, int(std::lround(float(r.w) * rScale))), h = std::max(1, int(std::lround(float(r.h) * rScale)));
		if (!FEnsureTargets(s_art[k], w, h)) { RestoreGl(save); return false; }
	}
	for (int k = 0; k < l.cviews; ++k)
	{
		const cane::coop::Rect& r = l.aview[size_t(k)];
		VIEWRT& rt = s_art[k];
		g_gl.fbo = rt.fbo; g_gl.fbc = rt.fbc; g_gl.rbo = rt.rbo; g_gl.fboMSAA = rt.fboMSAA;
		g_gl.rboColorMSAA = rt.rboColorMSAA; g_gl.rboDepthStencilMSAA = rt.rboDepthStencilMSAA;
		g_gl.renderWidth = rt.w; g_gl.renderHeight = rt.h;
		g_gl.width = float(r.w); g_gl.height = float(r.h);
		g_gl.outputWidth = r.w; g_gl.outputHeight = r.h;
		g_gl.presentX = 0; g_gl.presentY = 0; g_gl.presentWidth = r.w; g_gl.presentHeight = r.h;
		g_gl.aspectRatio = float(r.w) / float(r.h);
		g_gl.aspectMode = FitToScreen;
		g_gl.uiScale = std::min(float(r.w) / 640.0f, float(r.h) / 492.8f);
		g_gl.uiOrigin = glm::vec2((float(r.w) - 640.0f * g_gl.uiScale) * 0.5f, (float(r.h) - 492.8f * g_gl.uiScale) * 0.5f);
		SetBlotProjection(glm::ortho(0.0f, float(r.w), float(r.h), 0.0f, -1.0f, 1.0f));
		if (k == 0)
		{
			ResizeTvUiForFramebuffer();
			RepositionAllBlots();
		}
		g_sceneFbo = g_fMsaa ? rt.fboMSAA : rt.fbo;
		SCOPE scope(k);
		s_iview = k;
		RecalcCm(g_pcm);
		SetupCm(g_pcm);
		glBindFramebuffer(GL_FRAMEBUFFER, g_sceneFbo);
		glViewport(0, 0, rt.w, rt.h);
		glDisable(GL_SCISSOR_TEST);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glDepthMask(GL_TRUE);
		glClearColor(rgbaSky.r, rgbaSky.g, rgbaSky.b, rgbaSky.a);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
		glEnable(GL_DEPTH_TEST);
		RenderSw(g_psw, g_pcm);
		RenderUi(&g_ui);
		DrawSw(g_psw, g_pcm);
		DrawUi(&g_ui);
		glDisable(GL_DEPTH_TEST);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		DrawViewHud(k, float(r.w), float(r.h));
		if (k > 0) DrawPlayerMenu(k, float(r.w), float(r.h));
		s_iview = -1;
		if (g_fMsaa)
		{
			glBindFramebuffer(GL_READ_FRAMEBUFFER, rt.fboMSAA);
			glBindFramebuffer(GL_DRAW_FRAMEBUFFER, rt.fbo);
			glBlitFramebuffer(0, 0, rt.w, rt.h, 0, 0, rt.w, rt.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		}
	}
	RestoreGl(save);
	RecalcCm(g_pcm);
	ResizeTvUiForFramebuffer();
	RepositionAllBlots();
	glBindFramebuffer(GL_FRAMEBUFFER, g_sceneFbo);
	glViewport(0, 0, g_gl.renderWidth, g_gl.renderHeight);
	// (the scene target only carries the full-screen overlays now: the debug menu, the skip hint)
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	return true;
}

bool FShCoopPresent()
{
	if (!FSplitNow() || s_art[0].fbo == 0) return false;
	const cane::coop::Layout l = LayoutNow();
	const int hOut = g_gl.outputHeight;
	glScreenShader.Use();
	glActiveTexture(GL_TEXTURE0);
	glBindVertexArray(g_gl.sao);
	for (int k = 0; k < l.cviews; ++k)
	{
		const cane::coop::Rect r = l.aview[size_t(k)];
		glViewport(g_gl.presentX + r.x, hOut - g_gl.presentY - r.y - r.h, r.w, r.h);
		glBindTexture(GL_TEXTURE_2D, s_art[k].fbc);
		glDrawArrays(GL_TRIANGLES, 0, 6);
	}
	// the bar, the dividers, the notes: on the whole picture
	glViewport(g_gl.presentX, hOut - g_gl.presentY - g_gl.presentHeight, g_gl.presentWidth, g_gl.presentHeight);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	SetBlotProjection(glm::ortho(0.0f, float(g_gl.presentWidth), float(g_gl.presentHeight), 0.0f, -1.0f, 1.0f));
	for (const cane::coop::Rect& d : l.adivider)
		Quad(float(d.x), float(d.y), float(d.x + d.w), float(d.y + d.h), glm::vec4(0.04f, 0.05f, 0.09f, 1.0f));
	DrawSharedBar(l);
	if (!s_strNote.empty() && glfwGetTime() - s_tNote < 4.0 && g_pfont != nullptr)
	{
		const float u = g_gl.uiScale;
		const float a = float(std::min(1.0, (4.0 - (glfwGetTime() - s_tNote)) * 2.0));
		const float dx = DxStr(g_pfont, s_strNote, u * 0.42f);
		const float y = l.bar.empty() ? float(g_gl.presentHeight) * 0.5f : float(l.bar.y) - float(g_pfont->m_dyUnscaled) * u * 0.6f;
		Quad(float(g_gl.presentWidth) * 0.5f - dx * 0.5f - 8.0f * u, y - 3.0f * u, float(g_gl.presentWidth) * 0.5f + dx * 0.5f + 8.0f * u,
			y + float(g_pfont->m_dyUnscaled) * u * 0.42f * 1.2f, glm::vec4(0.0f, 0.0f, 0.0f, 0.6f * a));
		DrawStr(g_pfont, s_strNote, float(g_gl.presentWidth) * 0.5f, y, u * 0.42f, glm::vec4(1.0f, 1.0f, 1.0f, a), JH_Center);
	}
	SetBlotProjection(glm::ortho(0.0f, float(g_gl.width), float(g_gl.height), 0.0f, -1.0f, 1.0f));
	glDisable(GL_BLEND);
	// (the full-screen overlays drawn into the scene target, blended over everything)
	glViewport(g_gl.presentX, g_gl.presentY, g_gl.presentWidth, g_gl.presentHeight);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glScreenShader.Use();
	glBindTexture(GL_TEXTURE_2D, g_gl.fbc);
	glBindVertexArray(g_gl.sao);
	glDrawArrays(GL_TRIANGLES, 0, 6);
	glDisable(GL_BLEND);
	return true;
}

void ShCoopLevelChanged()
{
	for (auto& m : s_amptnstate) m.clear();
	s_aposTrail.clear();
	s_mpnear.clear();
	s_mpowner.clear();
	s_fSplitPrev = false;
	for (int k = 1; k < kMax; ++k)
	{
		s_aplayer[k].fCm = false;
		s_aplayer[k].fPlaced = false;
		s_aplayer[k].fHidden = false;
		if (s_aplayer[k].fMenu) s_aplayer[k].menu.close(0);
		s_aplayer[k].fMenu = false;
	}
}

int IplayerShCoopNear(const void* pvKey, float x, float y, float z)
{
	if (!FSplitNow()) return 0;
	const glm::vec3 pos(x, y, z);
	auto it = s_mpnear.find(pvKey);
	const int kPrev = it != s_mpnear.end() ? it->second : 0;
	int kBest = 0;
	float dBest = 1e30f;
	for (int k = 0; k < CplayersLive(); ++k)
	{
		JT* pjt = PjtPlayer(k);
		if (pjt == nullptr || (k > 0 && s_aplayer[k].fHidden)) continue;
		const PO* ppo = k == 0 ? (s_icur == 0 ? PpoCur() : nullptr) : s_aplayer[k].ppo;
		const glm::vec3 posPlayer = ppo != nullptr ? ppo->xf.posWorld : pjt->xf.posWorld;
		float d = glm::length(posPlayer - pos);
		if (k == kPrev) d *= 0.75f;   // (the one it deals with stays unless another is clearly nearer)
		if (d < dBest) dBest = d, kBest = k;
	}
	s_mpnear[pvKey] = kBest;
	return kBest;
}

int IplayerShCoopCur() { return s_icur; }

void ShCoopSetOwner(const void* pv, int iplayer)
{
	if (iplayer < 0) s_mpowner.erase(pv);
	else s_mpowner[pv] = iplayer;
}

int IplayerShCoopOwner(const void* pv)
{
	auto it = s_mpowner.find(pv);
	return it != s_mpowner.end() && it->second < CplayersLive() ? it->second : -1;
}

ShCoopScope::ShCoopScope(int iplayer)
{
	if (iplayer > 0 && s_icur == 0 && FSplitNow() && iplayer < CplayersLive() && s_aplayer[iplayer].pjt != nullptr)
	{
		Enter(iplayer);
		m_fIn = s_icur == iplayer;
	}
}

ShCoopScope::~ShCoopScope()
{
	if (m_fIn) Leave();
}

bool FShCoopSoundDist(const float* pposSound, float* psDist)
{
	const int cear = s_cear;
	if (cear < 2) return false;
	const glm::vec3 pos(pposSound[0], pposSound[1], pposSound[2]);
	float d = 1e30f;
	for (int i = 0; i < cear; ++i) d = std::min(d, glm::length(pos - s_aear[size_t(i)].pos));
	*psDist = d;
	return true;
}

void ShCoopSoundPan(const float* pposSound, float* pposCam, float* pvRight)
{
	const int cear = s_cear;
	if (cear < 2) return;
	const glm::vec3 pos(pposSound[0], pposSound[1], pposSound[2]);
	const EAR* pbest = nullptr;
	float d = 1e30f;
	for (int i = 0; i < cear; ++i)
		if (glm::length(pos - s_aear[size_t(i)].pos) < d) d = glm::length(pos - s_aear[size_t(i)].pos), pbest = &s_aear[size_t(i)];
	if (pbest == nullptr) return;
	for (int i = 0; i < 3; ++i) pposCam[i] = pbest->posCam[i], pvRight[i] = pbest->vRight[i];
}

void ShCoopTintCel(const JT* pjt, float* prgba)
{
	if (!s_settings.fMarkers || !FSplitNow()) return;
	const int k = IplayerShCoopFromSo(reinterpret_cast<const SO*>(pjt));
	if (k < 0) return;
	const cane::coop::Colour c = cane::coop::playerColour(k);
	// (the outline darkened toward the player's colour: still an outline, clearly theirs)
	prgba[0] = prgba[0] * 0.25f + c.r * 0.55f;
	prgba[1] = prgba[1] * 0.25f + c.g * 0.55f;
	prgba[2] = prgba[2] * 0.25f + c.b * 0.55f;
}

float ShCoopRenderFov(float radFov, float rAspect)
{
	if (s_iview < 0 || rAspect >= 4.0f / 3.0f || rAspect <= 0.1f) return radFov;
	const float radWide = 2.0f * std::atan(std::tan(radFov * 0.5f) * (4.0f / 3.0f) / rAspect);
	return std::min(radWide, radFov * 1.6f);
}

SO* PsoShCoopGuardEnemy(STEPGUARD* pstepguard)
{
	if (!FSplitNow() || pstepguard == nullptr) return nullptr;
	// (inside a player's context: that player, the one the guard is updated for)
	if (s_icur > 0) return s_aplayer[s_icur].ppo != nullptr ? s_aplayer[s_icur].ppo : s_aplayer[s_icur].pjt;
	SO* psoBest = nullptr;
	float dBest = 1e30f;
	SO* psoCur = pstepguard->psoSubscribe;
	for (int k = 0; k < CplayersLive(); ++k)
	{
		JT* pjt = PjtPlayer(k);
		if (pjt == nullptr || (k > 0 && s_aplayer[k].fHidden)) continue;
		PO* ppo = k == 0 ? PpoCur() : (s_aplayer[k].ppo != nullptr ? s_aplayer[k].ppo : pjt);
		if (ppo != static_cast<PO*>(pjt)) continue;   // (in a vault: out of the guards' reach)
		if (pjt->pvtpo->pfnJthsCurrentPo(pjt) == JTHS_Dead) continue;
		float d = glm::length(pjt->xf.posWorld - pstepguard->xf.posWorld);
		if (static_cast<SO*>(pjt) == psoCur) d *= 0.7f;   // (the one it chases stays its target unless another is much nearer)
		if (d < dBest) dBest = d, psoBest = pjt;
	}
	return psoBest;
}

bool FShCoopHideBlot(int blotk)
{
	if (s_iview < 0) return false;
	switch (blotk)
	{
	case BLOTK_Lives: case BLOTK_Clue: case BLOTK_Key: case BLOTK_Coin:
		return s_settings.fSharedBar;
	case BLOTK_Letterbox:
		// (a celebration's letterbox: the celebrating player's view only)
		return IplayerCelebrating() > 0 ? s_iview != IplayerCelebrating() : s_iview != 0;
	case BLOTK_Binoc: case BLOTK_Prompt: case BLOTK_Note: case BLOTK_Call:
		return s_iview != 0;   // (player 1's: the conversations and the notes are player 1's)
	default:
		return false;
	}
}

void ShCoopSetPlayers(int cplayers)
{
	InitOnce();
	const int n = std::clamp(cplayers, 1, kMax);
	const int nOld = s_settings.players;
	s_settings.players = n;
	s_seats.setPlayers(n);
	if (s_settings.fRemember) SaveSettings();
	if (n > 1 && s_seats.device(0).kind == cane::coop::DeviceKind::None) s_seats.assign(0, DeviceOfPlayer1Now());
	if (n == 1)
	{
		for (int k = 1; k < kMax; ++k) SetHidden(k, true);
		FreeTargets();
		Note("co-op off");
		return;
	}
	if (n > nOld)
		Note(std::to_string(n) + " players: each new player presses a button on their controller");
	// (more players than this level has Slys: the level reloads at its checkpoint with them, once the menu closed)
	if (n - 1 > s_cextraLoaded && g_psw != nullptr && g_transition.m_plevelCurrent != nullptr)
		s_fReload = true;
}

void ShCoopTeleport(int iplayerFrom, int iplayerTo) { TeleportTo(iplayerFrom, iplayerTo); }

const char* PchzShCoopSeat(int iplayer)
{
	static std::string s_str;
	const cane::coop::Device d = s_seats.device(iplayer);
	if (d.kind == cane::coop::DeviceKind::None)
		s_str = iplayer == 0 ? std::string("everything not taken") : std::string("press a button to join");
	else
		s_str = cane::coop::deviceName(d);
	return s_str.c_str();
}

bool FShCoopJoining() { return FOn() && s_seats.waiting() > 0; }

cane::coop::Settings& ShCoopSettings()
{
	InitOnce();
	return s_settings;
}

bool FShCoopTestStep(const std::string& action, const std::string& arg)
{
	auto two = [&arg](int* pa, int* pb) { return std::sscanf(arg.c_str(), "%d:%d", pa, pb) == 2; };
	int a = 0, b = 0;
	if (action == "coopnear" && two(&a, &b))
	{
		const int k = a - 1;
		JT* pjt = k >= 0 && k < CplayersLive() ? PjtPlayer(k) : nullptr;
		if (pjt == nullptr || g_psw == nullptr || b < 0 || b >= int(std::size(g_psw->aploCidHead))) return true;
		ALO* paloBest = nullptr;
		float dBest = 1e30f;
		for (LO* plo = g_psw->aploCidHead[b]; plo != nullptr; plo = plo->ploCidNext)
		{
			ALO* palo = reinterpret_cast<ALO*>(plo);
			if (b == CID_COIN || b == CID_CLUE || b == CID_KEY || b == CID_DPRIZE)
				if (reinterpret_cast<DPRIZE*>(palo)->dprizes != DPRIZES_Normal) continue;
			const float d = glm::length(palo->xf.posWorld - pjt->xf.posWorld);
			if (d < dBest) dBest = d, paloBest = palo;
		}
		if (paloBest == nullptr) { std::printf("coop: test: no object of class %d\n", b); return true; }
		const glm::vec3 pos = paloBest->xf.posWorld + glm::vec3(0.0f, 0.0f, 10.0f);
		PlaceJt(k, pos, std::atan2(pjt->xf.matWorld[0].y, pjt->xf.matWorld[0].x));
		std::printf("coop: test: player %d beside a class %d object %.0f away (oid %d)\n", a, b, dBest, int(paloBest->oid));
	}
	else if (action == "cooptpoid" && two(&a, &b))
	{
		// player K at the first object with that OID (+ 0 0 100), as the test aid's tpoid places player 1
		ALO* palo = nullptr;
		for (int cid = 0; cid < int(std::size(g_psw->aploCidHead)) && palo == nullptr; ++cid)
			for (LO* plo = g_psw->aploCidHead[cid]; plo != nullptr; plo = plo->ploCidNext)
				if (plo->oid == b && (plo->pvtlo->grfcid & 1U) != 0) { palo = reinterpret_cast<ALO*>(plo); break; }
		if (palo == nullptr || a < 1 || a > CplayersLive()) { std::printf("coop: test: no object %d\n", b); return true; }
		PlaceJt(a - 1, palo->xf.posWorld + glm::vec3(0.0f, 0.0f, 100.0f), 0.0f);
	}
	else if (action == "cooptp" && two(&a, &b))
		TeleportTo(a - 1, b - 1);
	else if (action == "coopdmg")
	{
		const int k = std::atoi(arg.c_str()) - 1;
		JT* pjt = k >= 0 && k < CplayersLive() ? PjtPlayer(k) : nullptr;
		if (pjt == nullptr) return true;
		SCOPE scope(k);
		ZPR zpr;
		InitZpr(&zpr, static_cast<ZPK>(1), nullptr);
		const int f = pjt->pvtpo->pfnFTakePoDamage(pjt, &zpr);
		std::printf("coop: test: player %d hit: %d (charms %d)\n", k + 1, f, g_pgsCur != nullptr ? g_pgsCur->ccharm : -1);
	}
	else if (action == "coopplayers")
		ShCoopSetPlayers(std::atoi(arg.c_str()));
	else if (action == "coopmenu")
	{
		const int k = std::atoi(arg.c_str()) - 1;
		if (k > 0 && k < kMax && !s_aplayer[k].fMenu) { s_aplayer[k].fMenu = true; s_aplayer[k].menu.open(); s_aplayer[k].menu.push(0); }
	}
	else if (action == "coopkey")
	{
		const int k = std::atoi(arg.c_str()) - 1;
		if (g_psw == nullptr) return true;
		for (LO* plo = g_psw->aploCidHead[CID_KEY]; plo != nullptr; plo = plo->ploCidNext)
		{
			KEY* pkey = reinterpret_cast<KEY*>(plo);
			if (pkey->dprizes == DPRIZES_Collect || pkey->dprizes == DPRIZES_Removed) continue;
			SCOPE scope(k);
			SetKeyDprizes(pkey, DPRIZES_Collect);
			std::printf("coop: test: the key given to player %d\n", k + 1);
			break;
		}
	}
	else
		return false;
	std::fflush(stdout);
	return true;
}

cane::coop::MenuHooks ShCoopMenuHooks(int iplayerSelf, std::function<void(const std::string&)> status)
{
	InitOnce();
	cane::coop::MenuHooks h;
	h.psettings = &s_settings;
	h.setPlayers = [](int n) { ShCoopSetPlayers(n); };
	h.seatText = [](int i) { return std::string(PchzShCoopSeat(i)); };
	h.inWorld = [](int i) { return i < CplayersLive() && PjtPlayer(i) != nullptr; };
	// (Sly 1's only character on foot is Sly: four Slys, each outlined in the player's colour)
	h.ccharacters = 1;
	h.characterName = [](int) { return std::string("Sly"); };
	h.setCharacter = [](int i, int c) { s_settings.acharacter[size_t(std::clamp(i, 0, kMax - 1))] = c; };
	h.iplayerSelf = iplayerSelf;
	h.teleportTo = [iplayerSelf](int i) { TeleportTo(iplayerSelf, i); };
	h.save = [] { SaveSettings(); };
	h.status = std::move(status);
	return h;
}
