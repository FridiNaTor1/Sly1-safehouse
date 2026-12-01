#pragma once
// SafeHouse builds only (CANE_SAFEHOUSE): ShadowNet, SafeHouse's optional online service (its client library, through
// <safehouse/shadownet/...>), in Sly 1 as in SafeHouse's Sly 2 and Sly 3:
//
// Cross-Saves. The slot menus (New / Load / Save Game: six rows, a page of the 30 slots, L1 / R1) have a
// "Cross-Saves..." entry under the slots. It opens a prompt (PRK_ShCloud) that shows the player's cloud save (its
// percent, level and play time as the slots show theirs, its date) and offers "Download" (into the first empty slot;
// with all 30 in use over Save 1, after the warning; the replaced file kept as a backup) and "Upload to Cloud...",
// which goes back to the slots to pick the save to upload (the cloud save it replaces shown before the Yes). Every
// request runs on a worker; the prompt waits with "Connecting to ShadowNet...". Signed out, unverified, an unofficial
// build or a platform without HTTPS: the reason instead.
//
// Speedrunner mode. The SafeHouse launcher starts the game with SAFEHOUSE_SPEEDRUN = sly1.any / sly1.100 /
// sly1.all-keys (and <user dir>/speedrun.txt) in a fresh temporary user folder. A real-time timer, top right, runs
// from the new game's start to the category's end, then the time goes to ShadowNet's board with the SafeHouse
// version and platform:
//   sly1.any       Clockwerk defeated (PlayEndingFromCompletionFlag(2): the ending and the credits)
//   sly1.all-keys  the same, with every key of the level table collected
//   sly1.100       CalculatePercentCompletion reaches 100 (every level's key, vault and Master Thief Sprint, every world)
// Not sent with the launcher's Debug mode on or a gameplay mod in the Mods folder (texture packs, the PS3 HD textures
// and language files do not count: shadownet/mods.h); the reason is shown.
#include "../resp.h"

struct PROMPT;

// ---- the slot menus' pages (prompt.cpp): the page shown (0-based), its line ("Page 2 / 5" in the game's language)
extern int g_iShSlotPage;
const char* PchzShSlotPage();

// ---- Cross-Saves (prompt.cpp)
void ShCloudOpen(PROMPT* pprompt);                 // the slot menus' Cross-Saves... entry
bool FShCloudUploadPick();                         // the slot menu picks the save to upload
void ShCloudUploadPicked(PROMPT* pprompt, int slot);   // a slot picked (-1: cancelled)
const char* PchzShCloudTitle();                    // PRK_ShCloud's text and its responses now
RESPK* ArespkShCloud(int* pcrespk);
int IrespkShCloudDefault();                        // the response selected when it shows
const char* PchzShRespk(RESPK respk);              // the Cross-Saves responses' text (nullptr: not one)
const char* PchzShUploadPickTitle();               // the slot menu's title while it picks the save to upload
void ExecuteShCloud(PROMPT* pprompt, RESPK respk);
void CancelShCloud(PROMPT* pprompt);
void UpdateShCloud(PROMPT* pprompt);               // each frame while PRK_ShCloud shows: the request's answer

// ---- speedrunner mode
void ShSpeedrunInit();               // main.cpp, the user folder known
void ShSpeedrunNewGame();            // a new game starts (the title's Start without a save, a slot's New Game)
void ShSpeedrunEnding(int completionFlag);   // game.cpp PlayEndingFromCompletionFlag
void ShSpeedrunFrame();              // main.cpp, each frame
void ShDrawSpeedrun();               // main.cpp, over the HUD
