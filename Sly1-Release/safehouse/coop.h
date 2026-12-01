#pragma once
// SafeHouse builds only (CANE_SAFEHOUSE): local split-screen co-op, 2 to 4 players, each with their own Sly, camera,
// controls, charms and HUD in their own part of the screen (SafeHouse's shared design: docs/COOP.md, the layout, the
// seats and the settings in <safehouse/coop.h>). Off (the default) changes nothing: no extra Sly is loaded and every
// hook below returns at once.
//
// The extra Slys: a level loads its Sly from the level file; with co-op on the same record is read again for each
// extra player (brx.cpp), so every Sly is the game's own, set up as the level sets up the first one. Only player 1's
// is the game's player (g_pjt, PpoCur()): the world, the scripts, the checkpoints and the conversations follow it.
// The others are updated by this module in turn, each in its own context: while player N's Sly moves, g_pjt,
// PpoCur(), the pad (g_joy), the camera (g_pcm's state) and the charms are player N's, then player 1's again.
//
// Shared: coins, clue bottles, keys, the vault, the moves and gadgets, the lives. Own: the Sly, the camera, the pad,
// the charms (health). A death of anyone sends everyone back to the checkpoint (the game reloads the level, as in
// single player). Cutscenes, conversations, movies, menus and the hub's selection screen are full screen and player
// 1's; the other Slys are hidden meanwhile and come back beside player 1. A vault, a door or a key's animation plays
// in its player's own view.
//
// Debug menu (Debug mode): the Co-Op page (Off / 2 / 3 / 4 players, each new player presses a button on their
// controller to join; the keyboard and mouse can be one player), and Teleport to Player. Players 2-4 open their own
// small menu (R1 + Select, or F10 for a keyboard player) in their view: Teleport to Player, Character, Close.
//
// Test aid: SAFEHOUSE_COOP="players=N[;seats=D1,D2,..][;log]" starts with co-op on: N players, the seats given as the
// devices (k: the keyboard + mouse, 0..15: the GLFW joystick); without seats player 1 has the keyboard (and any pad
// nobody else plays with) and the pads in slots 1..N-1 (joystick ids 0..) are players 2..N (SafeHouse's
// tools/sly1-smoke-hooks.cpp pads=N). log: every player's place, state and camera twice a second ("coop: split=...").
// With Remember Across Restarts (the Co-Op page) the choice is kept in <user dir>/Co-Op.ini.

struct GLFWwindow;
class SW;
class JT;
class PO;
class LO;
class ALO;
class SO;
struct JOY;
class CBinaryInputStream;
class STEPGUARD;

// --- state
// The players now (1: co-op off).
int CplayerShCoop();
// The split screen is up this frame: co-op on, the extra Slys loaded, player 1 plays Sly on foot with no cutscene,
// conversation, movie or menu up.
bool FShCoopSplit();
// A Sly of one of the players (P1 too); -1: no player's.
int IplayerShCoopFromSo(const SO* pso);

// --- loading (brx.cpp LoadSwObjectsFromBrx)
// After the level's own Sly (a top-level JT) was loaded from the stream: the extra players' Slys from the same record
// (ibStart: its first byte after the class / id / splice header; cpslStart: the world's proxy sources then: the
// record's own proxy sources are numbered from there, so each extra Sly reads them into the same slots, which then get
// the level's own back). Restores g_pjt and the stream's position.
void ShCoopLoadExtraJts(SW* psw, JT* pjtFirst, int oid, CBinaryInputStream* pbis, unsigned long ibStart, int cpslStart);

// sw.cpp: the world's proxy sources as they are added (ipsl: the source's index), and while an extra Sly is read, a
// fresh copy of the source a reference asks for (the level's own copies are left for the level); null otherwise.
void ShCoopNoteProxySource(int ipsl, LO* ploSource);
LO* PloShCoopProxySource(SW* psw, int ipsl);

// --- po.cpp
// While a player 2..N context is in: their PO (PpoCur), else null.
PO* PpoShCoopOverride();
// SwitchToPo / SwitchToIppo while a player 2..N context is in: their PO changes, not the game's player. True: done.
bool FShCoopSwitchToPo(PO* ppo);
// AddPoToList: the extra Slys are never in the game's player list (the game never switches to them).
bool FShCoopExtraPo(const PO* ppo);

// --- Input.cpp JOY::Update
// Whether this pad object reads the keyboard and the mouse (player 1's: unless another player took them).
bool FShCoopKeyboard(const JOY* pjoy);
// The gamepad this pad object reads: -2 none, -1 any not taken by another player (the game's own choice), else that
// joystick id.
int JidShCoopPad(const JOY* pjoy);
// Whether this pad object may read joystick jid (player 1: any pad no other player took).
bool FShCoopPadAllowed(const JOY* pjoy, int jid);
// Set while a pad object of a player without the keyboard reads its input: the key reads return nothing.
extern bool g_fShCoopNoKeys;
// mouseinput.cpp FMouseCameraJoy: the mouse turns this context's camera.
bool FShCoopMouseCamera();

// --- main.cpp
// After g_joy.Update: the joining, the other players' pads, a Start from any player (pauses all), their menus.
void ShCoopUpdateInput(GLFWwindow* window);
// Instead of the scene's RenderSw / RenderUi / DrawSw / DrawUi: every player's view into its own target. False: not
// split this frame (the game draws as usual).
bool FShCoopRenderViews();
// The picture on the default framebuffer (viewport and clear done): the views, the shared bar, the markers. False: not
// split (the game presents its own scene).
bool FShCoopPresent();
// After a level change (g_transition.Execute).
void ShCoopLevelChanged();

// --- update.cpp
// UpdateSwObjects, after player 1's own update: players 2..N's Slys (or what they control) with their pads.
void ShCoopUpdatePlayers(SW* psw, float dt);
// After UpdateCmLast(g_pcm): players 2..N's cameras.
void ShCoopUpdateCameras(float dt);

// cm.cpp RecalcCm: the drawn vertical field of view of a split-screen view (a view narrower than 4:3 widened to keep
// the 4:3 width of view); radFov unchanged outside the split.
float ShCoopRenderFov(float radFov, float rAspect);

// --- the world's objects that deal with "the player" (a guard, a sensor, a prize): each is updated in the context
// of one player, the nearest (sticky: it changes when another is clearly nearer), so a guard chases and hits whoever
// it is after, a laser zaps whoever walks into it, a coin flies into the bag of whoever collected it.
// The player (0..N-1) nearest to pos for this object (pvKey); 0 when the split screen is not up.
int IplayerShCoopNear(const void* pvKey, float x, float y, float z);
// The player whose context is in now (0: player 1, the game's own).
int IplayerShCoopCur();
// A prize's collector: its flight into the bag and its count happen in that player's context. -1: none.
void ShCoopSetOwner(const void* pv, int iplayer);
int IplayerShCoopOwner(const void* pv);
// Player iplayer's context while in scope (nothing for player 1, a nested scope, or co-op off).
class ShCoopScope
{
public:
	explicit ShCoopScope(int iplayer);
	~ShCoopScope();
	ShCoopScope(const ShCoopScope&) = delete;
	ShCoopScope& operator=(const ShCoopScope&) = delete;
private:
	bool m_fIn = false;
};

// sound.cpp: a positional sound is heard by the nearest player (the distance to their Sly) and panned for that
// player's camera. False / unchanged: not split (the game's own ear and camera).
bool FShCoopSoundDist(const float* pposSound, float* psDist);
void ShCoopSoundPan(const float* pposSound, float* pposCam, float* pvRight);

// stepzap.cpp RenderJtSelfZap: a player's Sly outlined in their colour (rgba: the outline's colour, changed in place).
void ShCoopTintCel(const JT* pjt, float* prgba);

// --- stepguard.cpp PsoEnemyStepguard: the player a guard goes after (the nearest Sly it can see); null: the game's
// own choice (co-op off).
SO* PsoShCoopGuardEnemy(STEPGUARD* pstepguard);

// --- blot.cpp DrawBlots: hide this HUD element in a player's view (the shared ones go to the shared bar).
bool FShCoopHideBlot(int blotk);

// --- debugmenu.cpp's test aid (SAFEHOUSE_DEBUGMENU): coopnear=K:CID (player K beside the object of class CID nearest
// to it, e.g. 88 a coin, 46 a clue bottle), cooptp=K:J (player K to player J), coopdmg=K (player K hit once),
// coopplayers=N, coopmenu=K (player K's own menu open), coopkey=K (the level's key given to player K). False: not a
// co-op step.
#include <string>
bool FShCoopTestStep(const std::string& action, const std::string& arg);

// --- debugmenu.cpp
// Player 1's menu: start / change co-op (n players), teleport player 1 to player `iplayer`.
void ShCoopSetPlayers(int cplayers);
void ShCoopTeleport(int iplayerFrom, int iplayerTo);
// The status of seat i for the menu ("Keyboard + Mouse", "DualSense", "press a button...").
const char* PchzShCoopSeat(int iplayer);
bool FShCoopJoining();
// The co-op options (the shared bar, the markers, the arrows, the views' resolution) for the Co-Op page
namespace cane { namespace coop { struct Settings; struct MenuHooks; } }
cane::coop::Settings& ShCoopSettings();
// The Co-Op page's hooks (platform/coop_menu.h menuRows) for player iplayerSelf's menu; status: the menu's note line.
#include <functional>
cane::coop::MenuHooks ShCoopMenuHooks(int iplayerSelf, std::function<void(const std::string&)> status);
