#pragma once
#include <iostream>
#include "../platform/platform.h"
#include <chrono>
#include <thread>

#include "transition.h"
#include "debug.h"
#include "mouse.h"
#include "render.h"
#include "frm.h"

// Game loop
int  main(int cphzArgs, char* aphzArgs[]);
// Initializing all the things needed for the game to run
void Startup(bool fStartGame = true, bool fVisible = true);
#ifdef CANE_MULTIPLAYER
// For the online session (ThiefRush's network/game_window.cpp), which starts the program without the title screen, loads
// the levels and says when a frame is drawn.
void DrawGameFrame();
void HookGameWindow(bool fInstall);   // (Windows: frames go on while the window is moved or resized)
extern double g_swapSeconds;          // how long the last buffer swap blocked
#endif

extern bool fQuitGame;
