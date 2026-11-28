#include "ui/devtools.h"

#include <cmath>
#include <cstdio>
#include <vector>

#include "gm/runtime.h"
#include "gm_ids.h"

namespace devtools {
namespace {

int oEnemy = -1, oKnocked = -1, oMisc = -1, oBoss = -1, oFiles = -1, oBossgun = -1, oEBullet = -1;
int oBullet = -1, oElevator = -1, oPlayer = -1;
struct Fat { int obj; int dead[2]; };
std::vector<Fat> fats;
Blockers last;
bool wantKill = false, wantExit = false;
int killFrames = 0;              // KILL ALL keeps firing at survivors (a wall can eat a bullet) for a while
std::vector<int> meleeSprites;   // the player's melee attack animations (objPlayerMouse's own list)
const char* const kMeleeSprites[] = {
    "sprPAttackKnife", "sprPAttackBat", "sprPAttackCrowbar", "sprPAttackPan", "sprPAttackPot", "sprPAttackMachete",
    "sprPAttackSledgeHammer", "sprPigButcherAttack", "sprPAttackNightStick", "sprPAttackPipe", "sprPAttackClub",
    "sprPAttackSword", "sprPAttackAxe", "sprPAttackPool", "sprPAttackPoolBroke", "sprPAttackPunch"};

int count(int o) { return o >= 0 ? (int)gm::instancesOf(o).size() : 0; }

// The game's own bullet, placed on the target and moving away from the player, so the target's
// objBullet collision event (blood, body, score, death sprite) runs this frame.
void shoot(gm::Inst* t, gm::Inst* from) {
    if (oBullet < 0 || !t || !t->alive) return;
    double dir = 0;
    if (from) {
        double dx = t->x - from->x, dy = t->y - from->y;
        if (dx != 0 || dy != 0) dir = std::atan2(-dy, dx) * 180.0 / 3.14159265358979;
    }
    gm::Inst* b = gm::instanceCreate(t->x, t->y, oBullet);
    if (!b) return;
    gm::setv(b, V_direction, gm::Value(dir));
    gm::setv(b, V_image_angle, gm::Value(dir));
    gm::setv(b, V_speed, gm::Value(1.0));
}

// Targets the game lets only bullets kill: waiters (objMiscEnemy) and the hotel fat men.
void gunOnlyTargets(std::vector<gm::Inst*>& out) {
    if (oMisc >= 0) for (gm::Inst* i : gm::instancesOf(oMisc)) out.push_back(i);
    for (const Fat& f : fats)
        for (gm::Inst* i : gm::instancesOf(f.obj))
            if (i->sprite_index != f.dead[0] && i->sprite_index != f.dead[1]) out.push_back(i);
}

gm::Inst* player() {
    if (oPlayer < 0) return nullptr;
    const auto& v = gm::instancesOf(oPlayer);
    return v.empty() ? nullptr : v.front();
}

}  // namespace

void init(const assets::Names& n) {
    oEnemy = n.find("objects", "objEnemy");
    oKnocked = n.find("objects", "objKnockedOut");
    oMisc = n.find("objects", "objMiscEnemy");
    oBoss = n.find("objects", "objBoss");
    oFiles = n.find("objects", "objFiles");
    oBossgun = n.find("objects", "objBossgun");
    oEBullet = n.find("objects", "objEBullet");
    oBullet = n.find("objects", "objBullet");
    oElevator = n.find("objects", "objElevator");
    oPlayer = n.find("objects", "objPlayer");
    const char* fatNames[][3] = {{"objFatmanEating", "sprFatmanEatingDie", ""},
                                 {"objFatmanTelephone", "sprFatmanTelephoneDie", ""},
                                 {"objFatmanShit", "sprFatmanShitDie", "sprFatmanShitDecapitated"}};
    for (auto& f : fatNames) {
        int o = n.find("objects", f[0]);
        if (o < 0) continue;
        fats.push_back({o, {n.find("sprites", f[1]), f[2][0] ? n.find("sprites", f[2]) : -1}});
    }
    for (const char* m : kMeleeSprites) {
        int sp = n.find("sprites", m);
        if (sp >= 0) meleeSprites.push_back(sp);
    }
}

void update(bool playing) {
    if (!playing) return;
    Blockers b;
    b.valid = true;
    b.enemy = count(oEnemy);
    b.knocked = count(oKnocked);
    b.misc = count(oMisc);
    b.boss = count(oBoss);
    b.files = count(oFiles);
    b.bossgun = count(oBossgun);
    b.ebullet = count(oEBullet);
    for (const Fat& f : fats)
        for (gm::Inst* i : gm::instancesOf(f.obj))
            if (i->sprite_index != f.dead[0] && i->sprite_index != f.dead[1]) ++b.fatAlive;
    b.done = gm::G ? gm::getv(gm::G, V_done).inum() : 0;
    if (oElevator >= 0)
        for (gm::Inst* e : gm::instancesOf(oElevator)) {
            ++b.elevators;
            if (gm::getv(e, V_index).num() >= 3) ++b.elevatorsOpen;
        }
    last = b;
}

const Blockers& blockers() { return last; }

std::string blockersLine() {
    const Blockers& b = last;
    char s[160];
    snprintf(s, sizeof s, "EXIT  enemy %d  ko %d  misc %d  fat %d  boss %d  files %d  done %d  lift %d/%d", b.enemy,
             b.knocked, b.misc, b.fatAlive, b.boss + b.bossgun, b.files, b.done, b.elevatorsOpen, b.elevators);
    return s;
}

void requestKillAll() { wantKill = true; }
void requestGoToExit() { wantExit = true; }
bool pending() { return wantKill || wantExit; }

void meleeAssist() {
    gm::Inst* p = player();
    if (!p || meleeSprites.empty()) return;
    bool attacking = false;
    for (int sp : meleeSprites) attacking |= p->sprite_index == sp;
    if (!attacking) return;
    // The swing reaches 12 px ahead of the player (objPlayerMouse moves its mask there to test hits).
    double dir = gm::getv(p, V_dir).num() * 3.14159265358979 / 180.0;
    double hx = p->x + std::cos(dir) * 12, hy = p->y - std::sin(dir) * 12;
    std::vector<gm::Inst*> targets;
    gunOnlyTargets(targets);
    for (gm::Inst* t : targets)
        if (std::hypot(t->x - hx, t->y - hy) < 18) shoot(t, p);
}

void runPending() {
    gm::Inst* p = player();
    if (!p) return;  // keep the request until the level is running again
    if (wantKill) {
        wantKill = false;
        killFrames = 60;
        // Knocked-out enemies have no bullet event (the player finishes them on the ground).
        if (oKnocked >= 0) {
            std::vector<gm::Inst*> ko = gm::instancesOf(oKnocked);
            for (gm::Inst* i : ko) if (i->alive) gm::instanceDestroy(i);
        }
    }
    if (killFrames > 0) {
        --killFrames;
        if (killFrames % 4 == 3) {  // a volley every 4 frames until nothing is left
            std::vector<gm::Inst*> targets;
            if (oEnemy >= 0) for (gm::Inst* i : gm::instancesOf(oEnemy)) targets.push_back(i);
            gunOnlyTargets(targets);
            if (targets.empty()) killFrames = 0;
            for (gm::Inst* t : targets) shoot(t, p);
        }
    }
    if (wantExit) {
        wantExit = false;
        if (oElevator >= 0 && !gm::instancesOf(oElevator).empty()) {
            gm::Inst* e = gm::instancesOf(oElevator).front();
            // Just in front of the doors, on the elevator's floor plate; its step pulls the player in.
            double x = e->x + gm::getv(e, V_addx).num() * 16, y = e->y + gm::getv(e, V_addy).num() * 16;
            p->x = p->xprevious = x;
            p->y = p->yprevious = y;
            gm::gridMarkDirty(p);
        }
    }
}

}  // namespace devtools
