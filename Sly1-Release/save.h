#pragma once
#include "blot.h"
#include "game.h"

#if defined(CANE_SAFEHOUSE)
// (SafeHouse) 30 slots, slot1.sav .. slot30.sav, shown six at a time: the slot menus' pages (L1 / R1, prompt.cpp)
inline constexpr int SAVE_SLOT_COUNT = 30;
#else
inline constexpr int SAVE_SLOT_COUNT = 6;
#endif
inline constexpr int SAVE_SLOT_ROWS = 6;   // the slot menus' rows (s_arespkSlots' slots)
inline constexpr int SAVE_SLOT_PAGES = SAVE_SLOT_COUNT / SAVE_SLOT_ROWS;

enum SAVEMENUSTATE
{
    SAVE_MENU_STATE_Nil = 0,
    SAVE_MENU_STATE_Selecting = 1,
    SAVE_MENU_STATE_Closing = 2
};

struct SAVEBLOT : public BLOT
{
    int fSaveComplete;
};

struct VIDEOSAVESETTINGS
{
    int fogType;
    int msaaEnabled;
    int msaaSamples;
    int frameRate;
    int internalResolutionHeight;
    float drawDistance;
    int windowMode;
    int vsyncEnabled;
    int aspectMode;
    float guiScale;
    int guiStyle;
    int keyboardBindings[BTN_MAX];
    int gamepadBindings[BTN_MAX];
    int disableControllerInputWhenUnfocused;
    int lastSaveSlot;
    int stereoEnabled;
    float musicVolume;
    float soundEffectsVolume;
    float dialogueVolume;
    int mouseCameraEnabled;
    int cutsceneSkipControlsEnabled;
    float mouseCameraSensitivity;
    int autoIconify;
    int anisotropicFiltering;
    float outputGamma;
    int textureFiltering;
    int monitorIndex;
    int resolutionScalePercent;
    float controllerDeadzone;
    char audioOutputDeviceId[256];
    char monitorName[128];
};

struct SAVEDATA
{
    SAVEMENUSTATE state;
    float stateStartTime;
    GS saveData[SAVE_SLOT_COUNT];
    GS* pgsCurrentSave;
    GS* pgsAttractSave;
    GS* pgsSelectedSave;
};

void StartupSaveBlot(SAVEBLOT* psaveblot);
void PostAutoSaveLoad(SAVEBLOT* psaveblot);
void SetSaveBlots(SAVEBLOT* psaveblot, BLOTS blots);
void DrawAutoSave(SAVEBLOT* psaveblot);

void StartupSaveData(SAVEDATA* psaveData);
bool SaveSystemSettings();
bool SaveCurrentGameToDisk(SAVEDATA* psaveData);
bool DeleteSaveSlotFromDisk(SAVEDATA* psaveData, int slot);
void AutosaveCurrentGame(SAVEDATA* psaveData);
void SetSaveManagerState(SAVEDATA* psavedata, SAVEMENUSTATE state);
int  LoadCurrentSave(SAVEDATA* psaveData);
#if defined(CANE_SAFEHOUSE)
// (SafeHouse, ShadowNet Cross-Saves: a downloaded save) slot read again from its file
void ShReloadSaveSlot(SAVEDATA* psaveData, int slot);
#endif

extern SAVEDATA g_saveData;
extern SAVEBLOT g_autosave;
