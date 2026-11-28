#pragma once

#include <string>

#include "assets/tables.h"

// Dev tools for testing on hardware (pause panel DEV tab, optional live line on the top screen).
// Everything acts through the game's own objects and events: KILL ALL fires the game's bullet into
// each enemy so their own death code runs (bodies, score, sprites the exits check).
namespace devtools {

void init(const assets::Names& names);

// What the floor's exits (objElevator, the player's STAGE CLEAR check) are still waiting for.
struct Blockers {
    int enemy = 0, knocked = 0, misc = 0, boss = 0, files = 0, bossgun = 0, ebullet = 0;
    int fatAlive = 0;   // hotel fat men not yet killed (they gate the CLEAN HIT elevator)
    int done = 0;       // global.done
    int elevators = 0, elevatorsOpen = 0;
    bool valid = false; // false while no level is running (the counts are from the last play frame)
};

// Call once per frame during play; keeps the last level's numbers for the pause panel.
void update(bool playing);
const Blockers& blockers();
std::string blockersLine();  // one-line summary for the top-screen dev line

// Queued actions: they run on the next play frame (while paused the level is parked).
void requestKillAll();
void requestGoToExit();
bool pending();
// Port fix: in the original only bullets kill waiters and the hotel fat men, and their exits wait
// for them, so a melee-only floor never opens. A melee swing that reaches one runs its own bullet
// death. Call after the game's step.
void meleeAssist();
// Runs queued actions; call during play, before the game's step.
void runPending();

}  // namespace devtools
