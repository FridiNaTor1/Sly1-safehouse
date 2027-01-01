#pragma once
// SafeHouse builds only (CANE_SAFEHOUSE), not the original's: the Interpol headquarters in Paris played again from
// Bentley's films in the Hideout (fmv.cpp). The level plays as in a new game, so its record in the save (flags, talks
// heard, checkpoint) starts empty; the player's own record is kept aside and comes back when the level is left, however
// it is left. A save written meanwhile (the autosave at the level's start, Save Game, Quit Game) has the player's own
// record too and the Hideout as its place: Continue starts there, not in the middle of the replay.
struct GS;

void ShParisReplayStart();          // from the Hideout, before the wipe to Paris
bool FShParisReplay();
void ShParisReplayLevel();          // the current level has changed (game.cpp SetupGame): over unless it is Paris
bool FShParisReplayEnded();         // once after it is over: the save's place is the Hideout already, so it is written here
void ShParisReplayDrop();           // another game state was loaded or begun: nothing to bring back
void ShParisReplaySave(GS& gs);     // a copy of the state about to be written
