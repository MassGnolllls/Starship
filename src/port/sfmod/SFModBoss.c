#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "SFModBoss.h"
#include "SFModGame.h"
#include "SFModAI.h"
#include "global.h"
#include "assets/ast_enmy_planet.h"
#include "assets/ast_enmy_space.h"
#include "assets/ast_sector_y.h"
#include "assets/ast_radio.h"

/*
 * Medium and Hard: the rules of the single bosses and missions (the user's spreadsheet). Easy is the original.
 * The general rules (boss health +50%/+100%, Star Wolf, enemy fire) are in SFModGame.c.
 *
 * Fighters: all-range enemy fighters the mod adds (Corneria's Granga fight, Sector Z, Bolse, Venom 2). They are
 * ordinary OBJ_ACTOR_ALLRANGE actors (aiType = their slot, like the levels' own enemies) marked in iwork[23];
 * the dogfight AI flies them. Tough fighters have Star Wolf's stats (on the radar they look like other enemies).
 */

// fox_co.c
extern void Corneria_CoCarrier_ChooseMissileTarget(Boss* this, f32 xPos, f32 yPos, f32 zPos, f32 arg4, s32 arg5,
                                                   s32 eventType);

static bool sBossDebug = false;

static u32 sRng = 0x1234567;

static u32 SFModBoss_Rand(void) {
    sRng ^= sRng << 13;
    sRng ^= sRng >> 17;
    sRng ^= sRng << 5;
    return sRng;
}

static f32 SFModBoss_RandF(void) {
    return (SFModBoss_Rand() & 0xFFFFFF) / (f32) 0x1000000;
}

static f32 SFModBoss_RandCentered(f32 range) {
    return (SFModBoss_RandF() - 0.5f) * range;
}

// Easy: e, Medium: m, Hard: h
static f32 SFModBoss_Pick(f32 e, f32 m, f32 h) {
    switch (SFModGame_Difficulty()) {
        case SFDIFF_MEDIUM:
            return m;
        case SFDIFF_HARD:
            return h;
        default:
            return e;
    }
}

static bool SFModBoss_On(void) {
    return gSFRun.active && !gVersusMode && SFModGame_Medium();
}

static void SFModBoss_Log(const char* text) {
    if (sBossDebug) {
        printf("[SFBoss] frame %d: %s\n", gGameFrameCount, text);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------------------------------------------
 * Fighters
 * ------------------------------------------------------------------------------------------------ */

#define SFFIGHTER_TAG 0x5F460000u
#define SFFIGHTER_SLOTS 60

typedef enum {
    SFFIGHTER_NONE,
    SFFIGHTER_SMALL,   // Corneria (Medium): small ships
    SFFIGHTER_STRONG,  // Corneria (Hard): stronger ships
    SFFIGHTER_REGULAR, // Venom 2: the regular enemies of the Star Wolf fight
    SFFIGHTER_TOUGH,   // Bolse, Venom 2 (Hard): Star Wolf's stats
    SFFIGHTER_TURRET,  // Sector Y: stationary cannons from the boss' ship
} SFFighterKind;

static s32 SFModBoss_FighterKind(Actor* a) {
    if ((a->obj.id == OBJ_ACTOR_ALLRANGE) && ((a->iwork[23] & 0xFFFF0000u) == SFFIGHTER_TAG)) {
        return (s32) (a->iwork[23] & 0xFFFF);
    }
    return SFFIGHTER_NONE;
}

static s32 SFModBoss_CountFighters(s32 kind) {
    s32 i;
    s32 n = 0;

    for (i = 0; i < SFFIGHTER_SLOTS; i++) {
        if ((gActors[i].obj.status == OBJ_ACTIVE) && (SFModBoss_FighterKind(&gActors[i]) == kind)) {
            n++;
        }
    }
    return ((gGameFrameCount % 20) < 12) ? n : 0; // blinking
}

// A fighter of the mod: chases target (AI360_FOX or an actor, -1: flies around) from (x, y, z), heading yRot
static s32 SFModBoss_FighterFirstSlot(void);
static void SFModBoss_GuardFighter(Actor* a);

static Actor* SFModBoss_SpawnFighter(s32 kind, f32 x, f32 y, f32 z, f32 yRot, s32 target) {
    s32 i;

    for (i = SFModBoss_FighterFirstSlot(); i < SFFIGHTER_SLOTS; i++) {
        Actor* a = &gActors[i];

        if (a->obj.status != OBJ_FREE) {
            continue;
        }
        Actor_Initialize(a);
        a->obj.status = OBJ_ACTIVE;
        a->obj.id = OBJ_ACTOR_ALLRANGE;
        a->obj.pos.x = x;
        a->obj.pos.y = y;
        a->obj.pos.z = z;
        a->rot_0F4.y = yRot;
        a->rot_0F4.x = 0.0f;
        a->obj.rot.y = yRot;
        a->aiType = i;
        a->aiIndex = target;
        a->state = (target >= 0) ? SF360_STATE_CHASE : SF360_STATE_ROAM;
        a->iwork[2] = AI360_FOX;
        a->fwork[0] = a->fwork[1] = 40.0f;
        a->drawShadow = (gLevelType == LEVELTYPE_PLANET);
        a->iwork[11] = 1;
        a->iwork[23] = SFFIGHTER_TAG | kind;
        switch (kind) {
            case SFFIGHTER_SMALL:
                a->health = 20;
                a->itemDrop = DROP_SILVER_RING_33p;
                break;
            case SFFIGHTER_STRONG:
                a->health = 60;
                a->itemDrop = DROP_SILVER_RING_50p;
                break;
            case SFFIGHTER_REGULAR:
                a->health = 30;
                a->itemDrop = DROP_SILVER_RING_33p;
                break;
            case SFFIGHTER_TOUGH:
                // Star Wolf's stats (the shields of Fox with three gold rings)
                a->health = SFModGame_StarWolfHealth();
                a->itemDrop = DROP_SILVER_STAR;
                break;
            case SFFIGHTER_TURRET:
                a->health = 30;
                a->itemDrop = DROP_SILVER_RING_50p;
                a->state = SF360_STATE_ROAM;
                a->aiIndex = -1;
                a->fwork[0] = a->fwork[1] = 0.0f;
                break;
        }
        Object_SetInfo(&a->info, a->obj.id);
        if (kind == SFFIGHTER_TURRET) {
            a->info.hitbox = SEGMENTED_TO_VIRTUAL(aSyLaserTurretHitbox);
            a->drawShadow = false;
        } else {
            AUDIO_PLAY_SFX((kind == SFFIGHTER_TOUGH) ? NA_SE_EN_WOLF_ENGINE : NA_SE_EN_ENGINE_01, a->sfxSource, 4);
        }
        return a;
    }
    return NULL;
}

bool SFModBoss_IsFighter(void* actorPtr) {
    return SFModBoss_FighterKind((Actor*) actorPtr) != SFFIGHTER_NONE;
}

bool SFModBoss_IsToughFighter(void* actorPtr) {
    return SFModBoss_FighterKind((Actor*) actorPtr) == SFFIGHTER_TOUGH;
}

bool SFModBoss_DrawFighter(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;

    switch (SFModBoss_FighterKind(a)) {
        case SFFIGHTER_SMALL:
        case SFFIGHTER_REGULAR:
            gSPDisplayList(gMasterDisp++, aVenomFighter1DL);
            Matrix_Translate(gGfxMatrix, 0.0f, 0.0f, -60.0f, MTXF_APPLY);
            Actor_DrawEngineGlow(a, EG_GREEN);
            return true;
        case SFFIGHTER_STRONG:
            gSPDisplayList(gMasterDisp++, aVenomFighter2DL);
            Matrix_Translate(gGfxMatrix, 0.0f, 0.0f, -60.0f, MTXF_APPLY);
            Actor_DrawEngineGlow(a, EG_ORANGE);
            return true;
        case SFFIGHTER_TOUGH:
            gSPDisplayList(gMasterDisp++, (gLevelType == LEVELTYPE_PLANET) ? aVenomFighter2DL : aVenomFighter3DL);
            Matrix_Translate(gGfxMatrix, 0.0f, 0.0f, -60.0f, MTXF_APPLY);
            Actor_DrawEngineGlow(a, EG_RED);
            return true;
        case SFFIGHTER_TURRET:
            gSPDisplayList(gMasterDisp++, aSyLaserTurretDL);
            return true;
        default:
            return false;
    }
}

bool SFModBoss_FighterHasTwinLaser(void* actorPtr) {
    s32 kind = SFModBoss_FighterKind((Actor*) actorPtr);

    return (kind == SFFIGHTER_STRONG) || (kind == SFFIGHTER_TOUGH);
}

// a target for a fighter: Fox or a member of the team that still flies (all-range team or the boss team)
static s32 SFModBoss_FighterTarget(s32 n) {
    s32 tries;

    if ((n % 2) == 0) {
        return AI360_FOX;
    }
    for (tries = 0; tries < 4; tries++) {
        s32 t = 1 + ((n / 2 + tries) % 4);
        Actor* a = &gActors[t];

        if ((a->obj.status == OBJ_ACTIVE) && (a->health > 0) &&
            ((a->obj.id == OBJ_ACTOR_TEAM_BOSS) || ((a->obj.id == OBJ_ACTOR_ALLRANGE) && (a->aiType >= AI360_FALCO) &&
                                                    (a->aiType <= AI360_PEPPY)))) {
            return t;
        }
    }
    return AI360_FOX;
}

// the fight in which the mod's fighters may shoot (where no all-range event handler says so)
bool SFModBoss_FightOn(void) {
    return SFModBoss_On() && (gPlayer[0].state == PLAYERSTATE_ACTIVE) && (gCurrentLevel == LEVEL_CORNERIA) &&
           (gLevelMode == LEVELMODE_ALL_RANGE);
}

// keep the fighters' targets valid (a team member that left)
static void SFModBoss_UpdateFighters(void) {
    static s32 sPrevStatus[SFFIGHTER_SLOTS];
    s32 i;

    for (i = AI360_ENEMY; i < SFFIGHTER_SLOTS; i++) {
        Actor* a = &gActors[i];
        s32 t;

        if (sBossDebug && (a->obj.status != sPrevStatus[i]) && (a->obj.id == OBJ_ACTOR_ALLRANGE)) {
            printf("[SFBoss]   actor %d status %d -> %d (kind %d health %d dmgSource %d dmgType %d pos %.0f %.0f %.0f, "
                   "Fox %.0f %.0f %.0f, boss %.0f %.0f %.0f) frame %d\n",
                   i, sPrevStatus[i], a->obj.status, SFModBoss_FighterKind(a), a->health, a->dmgSource, a->dmgType,
                   a->obj.pos.x, a->obj.pos.y, a->obj.pos.z, gPlayer[0].pos.x, gPlayer[0].pos.y, gPlayer[0].trueZpos,
                   gBosses[0].obj.pos.x, gBosses[0].obj.pos.y, gBosses[0].obj.pos.z, gGameFrameCount);
            fflush(stdout);
        }
        sPrevStatus[i] = a->obj.status;
        if ((a->obj.status != OBJ_ACTIVE) || (SFModBoss_FighterKind(a) == SFFIGHTER_NONE)) {
            continue;
        }
        if (sBossDebug && ((gGameFrameCount % 120) == 0)) {
            printf("[SFBoss]   fighter %d kind %d state %d target %d health %d pos %.0f %.0f %.0f dist %.0f\n", i,
                   SFModBoss_FighterKind(a), a->state, a->aiIndex, a->health, a->obj.pos.x, a->obj.pos.y, a->obj.pos.z,
                   sqrtf(SQ(a->obj.pos.x - gPlayer[0].pos.x) + SQ(a->obj.pos.z - gPlayer[0].trueZpos)));
            fflush(stdout);
        }
        if (a->iwork[21] != 0) {
            SFModBoss_GuardFighter(a); // it guards something
            continue;
        }
        t = a->aiIndex;
        if ((t > 0) && (t < SFFIGHTER_SLOTS) &&
            ((gActors[t].obj.status != OBJ_ACTIVE) || (gActors[t].health <= 0) ||
             ((gActors[t].obj.id == OBJ_ACTOR_TEAM_BOSS) && (gActors[t].state == 3)))) {
            a->aiIndex = AI360_FOX;
            a->state = SF360_STATE_CHASE;
        }
        if ((a->state == SF360_STATE_ROAM) && (gPlayer[0].state == PLAYERSTATE_ACTIVE) &&
            (((gGameFrameCount + i) % 64) == 0) && (SFModBoss_RandF() < 0.3f)) {
            a->aiIndex = SFModBoss_FighterTarget(SFModBoss_Rand() % 8);
            a->state = SF360_STATE_CHASE;
            a->iwork[2] = AI360_FOX;
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * Corneria
 *  Granga (easy route): 10 small ships (Hard: stronger ships) come with the boss and attack Fox and the
 *  team; the boss fires 3x (Hard 5x) as many rockets.
 *  Attack Carrier (hard route): all three hatches open at the same time; the enemies from the hatches fire at
 *  Fox (Hard: twice as often, and they try to ram him).
 * ------------------------------------------------------------------------------------------------ */

static bool sGrangaFightersSent;
static s32 sGrangaActiveFrames;

int32_t SFModBoss_GrangaMissiles(void) {
    if (!SFModBoss_On()) {
        return 1;
    }
    return (s32) SFModBoss_Pick(1.0f, 3.0f, 5.0f);
}

static void SFModBoss_CorneriaUpdate(void) {
    Boss* boss = &gBosses[0];
    s32 i;

    if ((boss->obj.status != OBJ_ACTIVE) || (gLevelMode != LEVELMODE_ALL_RANGE) ||
        (boss->obj.id != OBJ_BOSS_CO_GRANGA)) {
        sGrangaFightersSent = false;
        sGrangaActiveFrames = 0;
        return;
    }
    if (gPlayer[0].state == PLAYERSTATE_ACTIVE) {
        sGrangaActiveFrames++;
    }
    if (sBossDebug && ((gGameFrameCount % 120) == 0)) {
        printf("[SFBoss] Granga: missiles %d (team %d), health %d\n", ActorMissileSeek_ModeCheck(2),
               ActorMissileSeek_ModeCheck(0), boss->health);
        fflush(stdout);
    }
    // (a moment after Fox flies: the team has to be there to be a target)
    if (!sGrangaFightersSent && (sGrangaActiveFrames > 20)) {
        s32 kind = SFModGame_Hard() ? SFFIGHTER_STRONG : SFFIGHTER_SMALL;

        sGrangaFightersSent = true;
        for (i = 0; i < 10; i++) {
            f32 angle = (i * 36.0f + SFModBoss_RandF() * 20.0f) * M_DTOR;

            SFModBoss_SpawnFighter(kind, boss->obj.pos.x + sinf(angle) * 6500.0f, 1200.0f + SFModBoss_RandF() * 800.0f,
                                   boss->obj.pos.z + cosf(angle) * 6500.0f, angle / M_DTOR + 180.0f,
                                   SFModBoss_FighterTarget(i));
        }
        SFModBoss_Log("Granga: 10 fighters");
    }
}

// Carrier: Corneria_CoCarrier_Update calls this after its state machine (hatches: fwork[9] upper,
// fwork[10] bottom, fwork[11] left; states 4 = left hatch open, 5 = upper and bottom open)
void SFModBoss_CarrierUpdate(void* bossPtr, void* hatchPos) {
    Boss* this = (Boss*) bossPtr;
    Vec3f* p = (Vec3f*) hatchPos; // [0] left, [1] upper, [2] bottom hatch, relative to the carrier

    if (!SFModBoss_On() || ((this->state != 4) && (this->state != 5))) {
        return;
    }
    // all three hatches open together
    if (gBosses[1].state == 0) {
        this->fwork[11] = 120.0f;
    }
    if (gBosses[2].state == 0) {
        this->fwork[9] = 120.0f;
    }
    if (gBosses[3].state == 0) {
        this->fwork[10] = 120.0f;
    }
    if (this->state == 5) {
        // the left hatch sends its fighters also now (in state 4 it does every 20 frames)
        if ((this->fwork[2] > 60.0f) && (gBosses[1].state == 0) && (this->timer_054 == 0)) {
            this->timer_054 = 20;
            Corneria_CoCarrier_ChooseMissileTarget(this, p[0].x, p[0].y, p[0].z, 30.0f, 0, 1);
        }
    } else {
        // the upper and bottom hatches fire their missiles also now (once per opening)
        if ((this->fwork[0] > 60.0f) && (gBosses[2].state == 0) && (this->swork[1] == 0)) {
            Corneria_CoCarrier_ChooseMissileTarget(this, p[1].x, p[1].y + 50.0f, p[1].z, 45.0f, 0, 0);
            AUDIO_PLAY_SFX(NA_SE_EN_BARREL_SHOT, this->sfxSource, 4);
            Corneria_CoCarrier_ChooseMissileTarget(this, p[1].x, p[1].y - 50.0f, p[1].z, 40.0f, 0, 0);
            this->swork[1] = 1;
        }
        if ((this->fwork[1] > 60.0f) && (gBosses[3].state == 0) && (this->swork[2] == 0)) {
            Corneria_CoCarrier_ChooseMissileTarget(this, p[2].x, p[2].y + 50.0f, p[2].z, 35.0f, 0, 0);
            AUDIO_PLAY_SFX(NA_SE_EN_BARREL_SHOT, this->sfxSource, 4);
            Corneria_CoCarrier_ChooseMissileTarget(this, p[2].x, p[2].y - 50.0f, p[2].z, 30.0f, 0, 0);
            this->swork[2] = 1;
        }
    }
}

// the carrier's hatch enemies (seeking missiles) fire aimed lasers at Fox; Hard: twice as often, and they go
// for Fox himself (ram him)
static void SFModBoss_CarrierEnemies(void) {
    s32 i;

    if ((gBosses[0].obj.status != OBJ_ACTIVE) || (gBosses[0].obj.id != OBJ_BOSS_CO_CARRIER) ||
        (gLevelMode != LEVELMODE_ON_RAILS) || (gPlayer[0].state != PLAYERSTATE_ACTIVE)) {
        return;
    }
    if (sBossDebug && ((gGameFrameCount % 30) == 0)) {
        printf("[SFBoss] carrier state %d hatches %.0f %.0f %.0f (parts %d %d %d), missiles %d (team %d)\n",
               gBosses[0].state, gBosses[0].fwork[0], gBosses[0].fwork[1], gBosses[0].fwork[2], gBosses[1].state,
               gBosses[2].state, gBosses[3].state, ActorMissileSeek_ModeCheck(2), ActorMissileSeek_ModeCheck(0));
        fflush(stdout);
    }
    for (i = 0; i < SFFIGHTER_SLOTS; i++) {
        Actor* a = &gActors[i];
        s32 period = SFModGame_Hard() ? 20 : 40;
        f32 dz;

        if ((a->obj.status != OBJ_ACTIVE) ||
            ((a->obj.id != OBJ_ACTOR_MISSILE_SEEK_TEAM) && (a->obj.id != OBJ_ACTOR_MISSILE_SEEK_PLAYER))) {
            continue;
        }
        if (SFModGame_Hard() && (a->iwork[2] != 0) && (a->iwork[1] != 10000)) {
            a->iwork[1] = 10000; // after Fox
        }
        dz = a->obj.pos.z - gPlayer[0].trueZpos;
        if ((((gGameFrameCount + i * 7) % period) == 0) && (dz < -700.0f) && (dz > -6000.0f)) {
            Effect_EnemyLaser(OBJ_EFFECT_ENEMY_LASER_1, a->obj.pos.x, a->obj.pos.y, a->obj.pos.z, gEnemyShotSpeed);
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * Meteo: Meteo Crusher
 *  1st phase: the counter attack (the shield charges up from Fox's hits) charges 2x (Hard 4x) as fast and
 *             always aims at Fox
 *  2nd phase: the cooldown between the big laser attacks is 50% (Hard 80%) shorter, and the boss pulls Fox
 *             in, the closer he is the stronger (new)
 *  3rd phase: the double drill laser lasts 50% (Hard 100%) longer, rockets come 50% (Hard 80%) sooner
 * ------------------------------------------------------------------------------------------------ */

#define SF_AIMED_MARK 12345.0f

int32_t SFModBoss_MeteoCounterCharge(int32_t base) {
    return SFModBoss_On() ? base * (s32) SFModBoss_Pick(1.0f, 2.0f, 4.0f) : base;
}

// aim the counter attack's shots (Effect370, just spawned) at Fox
void SFModBoss_MeteoCounterFired(void) {
    s32 i;

    if (!SFModBoss_On()) {
        return;
    }
    for (i = 0; i < ARRAY_COUNT(gEffects); i++) {
        Effect* e = &gEffects[i];
        f32 dx;
        f32 dy;
        f32 dz;
        f32 len;

        if ((e->obj.status != OBJ_INIT) || (e->obj.id != OBJ_EFFECT_370) || (e->state == 1) ||
            (e->unk_60.x == SF_AIMED_MARK)) {
            continue;
        }
        dx = gPlayer[0].pos.x - e->obj.pos.x;
        dy = gPlayer[0].pos.y - e->obj.pos.y;
        dz = gPlayer[0].trueZpos - e->obj.pos.z;
        len = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
        if (len < 1.0f) {
            continue;
        }
        e->vel.x = dx / len * 80.0f + gPathVelX;
        e->vel.y = dy / len * 80.0f + gPathVelY;
        e->vel.z = dz / len * 80.0f - gPathVelZ;
        e->unk_60.x = SF_AIMED_MARK;
    }
}

bool SFModBoss_MeteoCounterAimed(void* effectPtr) {
    return ((Effect*) effectPtr)->unk_60.x == SF_AIMED_MARK;
}

int32_t SFModBoss_MeteoCooldown(int32_t frames) {
    return SFModBoss_On() ? (s32) (frames * SFModBoss_Pick(1.0f, 0.5f, 0.2f)) : frames;
}

int32_t SFModBoss_MeteoDrill(int32_t frames) {
    return SFModBoss_On() ? (s32) (frames * SFModBoss_Pick(1.0f, 1.5f, 2.0f)) : frames;
}

static s32 sMeteoRocketTimer;

static s32 SFModBoss_TestPhase(void) {
    static s32 sPhase = -2;

    if (sPhase == -2) {
        sPhase = (getenv("SFMOD_TEST_PHASE") != NULL) ? atoi(getenv("SFMOD_TEST_PHASE")) : -1;
    }
    return sPhase;
}

static void SFModBoss_MeteoUpdate(void) {
    Boss* b = &gBosses[0];
    Player* pl = &gPlayer[0];

    if ((b->obj.status != OBJ_ACTIVE) || (b->obj.id != OBJ_BOSS_ME_CRUSHER) || (pl->state != PLAYERSTATE_ACTIVE)) {
        return;
    }
    if (sBossDebug && ((gGameFrameCount % 30) == 0)) {
        printf("[SFBoss] Meteo: state %d timer %d parts %d %d %d %d core %d %d %d, shield %d charge %d, pull at %.0f\n",
               b->state, b->timer_050, b->swork[2], b->swork[3], b->swork[4], b->swork[5], b->swork[6], b->swork[7],
               b->swork[8], gBosses[1].state, gBosses[1].swork[0],
               sqrtf(SQ(b->obj.pos.x - pl->pos.x) + SQ(b->obj.pos.y - pl->pos.y) + SQ(b->obj.pos.z - pl->trueZpos)));
        fflush(stdout);
    }
    // tests: skip to a phase
    if ((SFModBoss_TestPhase() >= 2) && (b->state == 3) && (gBossFrameCount > 600)) {
        b->swork[2] = b->swork[3] = b->swork[4] = b->swork[5] = 0;
    }
    if ((SFModBoss_TestPhase() >= 3) && (b->state == 7)) {
        b->swork[6] = 0;
    }
    // 2nd phase: pulled towards the boss, the closer the stronger
    if ((b->state >= 5) && (b->state <= 7)) {
        f32 dx = b->obj.pos.x - pl->pos.x;
        f32 dy = b->obj.pos.y - pl->pos.y;
        f32 dz = b->obj.pos.z - pl->trueZpos;
        f32 d = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
        f32 dxy = sqrtf(SQ(dx) + SQ(dy));
        f32 strength = SFModBoss_Pick(0.0f, 5.0f, 7.0f) * CLAMP(1.0f - d / 6000.0f, 0.0f, 1.0f);

        if (dxy > 30.0f) {
            pl->pos.x += dx / dxy * strength;
            pl->pos.y += dy / dxy * strength;
        }
    }
    // 3rd phase: more rockets (the boss itself fires one pair per drill laser)
    if ((b->state == 9) || (b->state == 10)) {
        s32 interval = (s32) SFModBoss_Pick(1000000.0f, 200.0f, 50.0f);

        if (++sMeteoRocketTimer >= interval) {
            sMeteoRocketTimer = 0;
            b->swork[18] = 2;
        }
    } else {
        sMeteoRocketTimer = 100;
    }
}

/* ------------------------------------------------------------------------------------------------
 * Sector X: Spyborg
 *  1st phase: the blue star attack from the eyes lasts 3x as long and spreads 50% (Hard 100%) more; the other
 *             attacks (punches) are 50% (Hard 100%) faster; the fists are aimed at Fox when they're fired and
 *             home in on him a little in flight (Hard: fists 50% faster)
 *  2nd phase: 50% (Hard 80%) less time before an attack, no taunting between the attacks
 * ------------------------------------------------------------------------------------------------ */

// a faster animation: extra frames (kind 1: punches +50/+100%, kind 2: wait before the throw -50/-80%), but never
// over the frame where something happens (keyFrame)
void SFModBoss_SpyborgFaster(void* bossPtr, int32_t kind, int32_t keyFrame) {
    Boss* b = (Boss*) bossPtr;
    s32 extra;

    if (!SFModBoss_On()) {
        return;
    }
    if (kind == 1) {
        extra = SFModGame_Hard() ? 1 : (gGameFrameCount & 1);
    } else {
        extra = SFModGame_Hard() ? 4 : 1;
    }
    if ((b->animFrame < keyFrame) && (b->animFrame + extra > keyFrame)) {
        extra = keyFrame - b->animFrame;
    }
    b->animFrame += extra;
}

// fists (state 5): fired straight at Fox (they line up with him right away), then homing a little
float SFModBoss_SpyborgFistTurn(void* bossPtr, float step, bool left) {
    Boss* b = (Boss*) bossPtr;
    s32 launchTimer = left ? 70 : 100; // when the fist leaves (timer_050 counts down from 100)

    if (SFModBoss_On() && (b->timer_050 <= launchTimer) && (b->timer_050 > launchTimer - 14)) {
        return MIN(step, 80.0f);
    }
    return MIN(step, 5.0f);
}

float SFModBoss_SpyborgFistSpeed(void) {
    return SFModBoss_On() ? SFModBoss_Pick(1.0f, 1.0f, 1.5f) : 1.0f;
}

int32_t SFModBoss_SpyborgEyeEnd(int32_t end) {
    // the eyes fire from frame 41 on: 10 frames in the original, 30 now
    return SFModBoss_On() ? 70 : end;
}

void SFModBoss_SpyborgEyeSpread(void) {
    s32 i;
    f32 spread;

    if (!SFModBoss_On()) {
        return;
    }
    spread = SFModBoss_Pick(0.0f, 5.0f, 10.0f);
    for (i = 0; i < ARRAY_COUNT(gEffects); i++) {
        Effect* e = &gEffects[i];

        if ((e->obj.status == OBJ_INIT) && (e->obj.id == OBJ_EFFECT_377) && (e->unk_60.x != SF_AIMED_MARK)) {
            e->unk_60.x = SF_AIMED_MARK;
            SFModGame_TurnShot(e, SFModBoss_RandCentered(2.0f * spread), SFModBoss_RandCentered(1.5f * spread));
        }
    }
}

// Slippy comes to the fight (and is knocked out to Titania) 50% (Hard 100%) later
int32_t SFModBoss_SpyborgSlippyTime(int32_t frames) {
    return SFModBoss_On() ? (int32_t) (frames * SFModBoss_Pick(1.0f, 1.5f, 2.0f)) : frames;
}

bool SFModBoss_SpyborgNoTaunt(void) {
    return SFModBoss_On();
}

/* ------------------------------------------------------------------------------------------------
 * Stationary cannons (Sector Y): they turn to Fox and fire at him when he's in range; they can be shot down
 * ------------------------------------------------------------------------------------------------ */

bool SFModBoss_UpdateTurret(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    Player* pl = &gPlayer[0];
    RadarMark* mark;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;

    if (SFModBoss_FighterKind(a) != SFFIGHTER_TURRET) {
        return false;
    }
    a->vel.x = a->vel.y = a->vel.z = 0.0f;
    dx = pl->pos.x - a->obj.pos.x;
    dy = pl->pos.y - a->obj.pos.y;
    dz = pl->trueZpos - a->obj.pos.z;
    dist = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
    Math_SmoothStepToAngle(&a->obj.rot.y, Math_RadToDeg(Math_Atan2F(dx, dz)), 0.2f, 6.0f, 0.0f);
    a->obj.rot.x = 0.0f;
    if (a->timer_0BC == 0) {
        a->timer_0BC = (s32) SFModBoss_Pick(60.0f, 50.0f, 35.0f) + (SFModBoss_Rand() % 15);
        if ((pl->state == PLAYERSTATE_ACTIVE) && (dist < 6000.0f) && (dist > 300.0f)) {
            Effect_EnemyLaser(OBJ_EFFECT_ENEMY_LASER_1, a->obj.pos.x, a->obj.pos.y + 60.0f, a->obj.pos.z,
                              gEnemyShotSpeed);
        }
    }
    mark = &gRadarMarks[a->index];
    mark->enabled = true;
    mark->type = a->aiType;
    mark->pos = a->obj.pos;
    mark->yRot = a->obj.rot.y;
    return true;
}

/* ------------------------------------------------------------------------------------------------
 * Sector Y: the Shoguns (all-range). First the two smaller ones fight (the "mid-bosses"), then the leader comes
 * off his ship (the boss).
 *  mid-bosses: 100% (Hard 200%) faster, fire 100% (Hard 200%) more often, actively chase Fox and the team
 *  boss: the two mid-bosses come with him and come back 60 s (Hard 30 s) after they're shot down; his ship sets
 *  out stationary cannons during the fight (Hard: twice as often); he chases Fox and the team; the team tries
 *  harder against the Shoguns. Hard: on his ship he heals 1% of his health per second and fires twice as often.
 * ------------------------------------------------------------------------------------------------ */

static s32 sSyRespawn[3];      // frames until a mid-boss comes back (0: not waiting)
static bool sSyPhaseB;         // the leader is out
static s32 sSyCannonTimer;

static bool SFModBoss_SyLeaderOnShip(Boss* b) {
    Scenery360* ship = &gScenery360[0];

    // (he only goes up onto his ship while both mid-bosses are down, SectorY_8019B5CC)
    return (b->health > 0) && (gBosses[1].health <= 0) && (gBosses[2].health <= 0) && (b->obj.pos.y > 600.0f) &&
           (fabsf(ship->obj.pos.x - b->obj.pos.x) < 2500.0f) && (fabsf(ship->obj.pos.z - b->obj.pos.z) < 5000.0f);
}

void SFModBoss_ShogunInit(void* bossPtr) {
    Boss* b = (Boss*) bossPtr;

    if (!SFModBoss_On() || (b->index == 0)) {
        return;
    }
    b->fwork[45] *= SFModBoss_Pick(1.0f, 2.0f, 3.0f);
}

int32_t SFModBoss_ShogunFireTimer(void* bossPtr, int32_t frames) {
    Boss* b = (Boss*) bossPtr;

    if (!SFModBoss_On()) {
        return frames;
    }
    if (b->index != 0) {
        return MAX(frames / (s32) SFModBoss_Pick(1.0f, 2.0f, 3.0f), 4);
    }
    if (SFModGame_Hard() && SFModBoss_SyLeaderOnShip(b)) {
        return MAX(frames / 2, 4);
    }
    return frames;
}

static void SFModBoss_SyExplode(Boss* b) {
    s32 i;

    Effect386_Spawn1(b->obj.pos.x, b->obj.pos.y, b->obj.pos.z, b->vel.x, b->vel.y, b->vel.z, 8.0f, 10);
    Effect_Effect384_Spawn(b->obj.pos.x, b->obj.pos.y, b->obj.pos.z, 8.0f, 5);
    for (i = 0; i < 8; i++) {
        func_effect_80079618(b->obj.pos.x + SFModBoss_RandCentered(400.0f), b->obj.pos.y + SFModBoss_RandCentered(400.0f),
                             b->obj.pos.z + SFModBoss_RandCentered(400.0f), 2.0f);
    }
    AUDIO_PLAY_SFX(NA_SE_EN_MS_EXPLOSION_S, b->sfxSource, 4);
    Object_Kill(&b->obj, b->sfxSource);
}

// a hit on a Shogun (before the original applies it): the mid-bosses that came back die without the cutscene
bool SFModBoss_ShogunHit(void* bossPtr) {
    Boss* b = (Boss*) bossPtr;

    if (!SFModBoss_On() || (b->index == 0) || !sSyPhaseB || (b->health - b->damage > 0)) {
        return false;
    }
    b->health = 0;
    BonusText_Display(b->obj.pos.x, b->obj.pos.y, b->obj.pos.z, 3);
    gHitCount += 4;
    D_ctx_80177850 = 15;
    SFModBoss_SyExplode(b);
    sSyRespawn[b->index] = (s32) SFModBoss_Pick(0.0f, 60.0f, 30.0f) * 30;
    SFModBoss_Log("Sector Y: a mid-boss is down");
    return true;
}

static void SFModBoss_SySpawnShogun(s32 i, Boss* leader) {
    Boss* b = &gBosses[i];
    f32 side = (i == 1) ? 1.0f : -1.0f;

    Boss_Initialize(b);
    b->obj.status = OBJ_INIT;
    b->obj.id = OBJ_BOSS_SY_SHOGUN;
    b->obj.pos.x = leader->obj.pos.x + side * 2500.0f;
    b->obj.pos.y = 0.0f;
    b->obj.pos.z = leader->obj.pos.z + 1500.0f;
    Object_SetInfo(&b->info, b->obj.id);
    sSyRespawn[i] = 0;
}

static void SFModBoss_SectorYUpdate(void) {
    Boss* leader = &gBosses[0];
    Player* pl = &gPlayer[0];
    s32 i;

    if ((gLevelMode != LEVELMODE_ALL_RANGE) || (leader->obj.id != OBJ_BOSS_SY_SHOGUN) ||
        (leader->obj.status == OBJ_FREE)) {
        sSyPhaseB = false;
        return;
    }
    if (sBossDebug && ((gGameFrameCount % 60) == 0)) {
        printf("[SFBoss] Sector Y: phase %d leader health %d y %.0f onShip %d, mid %d/%d %d/%d respawn %d %d\n", sSyPhaseB,
               leader->health, leader->obj.pos.y, SFModBoss_SyLeaderOnShip(leader), gBosses[1].obj.status,
               gBosses[1].health, gBosses[2].obj.status, gBosses[2].health, sSyRespawn[1], sSyRespawn[2]);
        fflush(stdout);
    }
    // the Shoguns chase their targets (Fox or the nearest of the team: fwork[18..20]) instead of dashing past
    for (i = 0; i < 3; i++) {
        Boss* b = &gBosses[i];

        if ((b->obj.status != OBJ_ACTIVE) || (b->obj.id != OBJ_BOSS_SY_SHOGUN) || (b->health <= 0) ||
            (b->swork[20] != 3) || (pl->state != PLAYERSTATE_ACTIVE) || ((i == 0) && !sSyPhaseB)) {
            continue;
        }
        Math_SmoothStepToAngle(&b->rot_078.y,
                               Math_RadToDeg(Math_Atan2F(b->fwork[18] - b->obj.pos.x, b->fwork[20] - b->obj.pos.z)),
                               0.2f, (i == 0) ? 2.0f : 3.0f, 0.0f);
        b->fwork[11] = SIN_DEG(b->rot_078.y) * b->fwork[45];
        b->fwork[13] = COS_DEG(b->rot_078.y) * b->fwork[45];
    }
    if (!sSyPhaseB) {
        // tests: the mid-bosses go down one after the other
        if ((SFModBoss_TestPhase() >= 2) && (gBossFrameCount > 400) && (pl->state == PLAYERSTATE_ACTIVE)) {
            for (i = 1; i < 3; i++) {
                if ((gBosses[i].obj.status == OBJ_ACTIVE) && (gBosses[i].health > 0) && ((gGameFrameCount % 200) == 0)) {
                    gBosses[i].dmgType = DMG_BEAM;
                    gBosses[i].damage = 100;
                    break;
                }
            }
        }
        if ((leader->swork[34] != 0) && (leader->health > 0) && (pl->state == PLAYERSTATE_ACTIVE)) {
            // the leader is out: the two mid-bosses come with him
            sSyPhaseB = true;
            sSyCannonTimer = 300;
            for (i = 1; i < 3; i++) {
                if (gBosses[i].obj.status == OBJ_FREE) {
                    SFModBoss_SySpawnShogun(i, leader);
                }
            }
            SFModBoss_Log("Sector Y: the leader is out, mid-bosses back");
        }
        return;
    }
    if (leader->health <= 0) {
        // the fight is won: the rest goes down with him
        for (i = 1; i < 3; i++) {
            if ((gBosses[i].obj.status == OBJ_ACTIVE) && (gBosses[i].obj.id == OBJ_BOSS_SY_SHOGUN)) {
                SFModBoss_SyExplode(&gBosses[i]);
            }
            sSyRespawn[i] = 0;
        }
        for (i = AI360_ENEMY; i < SFFIGHTER_SLOTS; i++) {
            if ((gActors[i].obj.status == OBJ_ACTIVE) && (SFModBoss_FighterKind(&gActors[i]) == SFFIGHTER_TURRET)) {
                gActors[i].obj.status = OBJ_DYING;
                gActors[i].timer_0BC = 20;
            }
        }
        return;
    }
    if (pl->state != PLAYERSTATE_ACTIVE) {
        return;
    }
    // mid-bosses come back
    for (i = 1; i < 3; i++) {
        if ((sSyRespawn[i] > 0) && (--sSyRespawn[i] == 0) && (gBosses[i].obj.status == OBJ_FREE)) {
            SFModBoss_SySpawnShogun(i, leader);
            SFModBoss_Log("Sector Y: a mid-boss is back");
        }
    }
    // cannons from the ship
    if (--sSyCannonTimer <= 0) {
        Scenery360* ship = &gScenery360[0];

        sSyCannonTimer = (s32) SFModBoss_Pick(0.0f, 600.0f, 300.0f);
        if (SFModBoss_CountFighters(SFFIGHTER_TURRET) < 8) {
            SFModBoss_SpawnFighter(SFFIGHTER_TURRET, ship->obj.pos.x + SFModBoss_RandCentered(5000.0f),
                                   200.0f + SFModBoss_RandF() * 1300.0f,
                                   ship->obj.pos.z + SFModBoss_RandCentered(10000.0f), 0.0f, -1);
            SFModBoss_Log("Sector Y: a cannon from the ship");
        }
    }
    // Hard: on his ship he heals 1% of his health per second
    if (SFModGame_Hard() && SFModBoss_SyLeaderOnShip(leader) && ((gGameFrameCount % 20) == 0) &&
        (leader->health < 150)) {
        leader->health++;
    }
}

// boss fights where the team tries harder (fires more): Sector Y
int32_t SFModBoss_TeamAttackGap(void) {
    return (SFModBoss_On() && (gCurrentLevel == LEVEL_SECTOR_Y)) ? 4 : 9;
}

bool SFModBoss_TeamAttacksBoss(void) {
    return SFModBoss_On() && (gCurrentLevel == LEVEL_SECTOR_Y);
}

/* ------------------------------------------------------------------------------------------------
 * Solar: Vulkain
 *  attack cooldown -50% (Hard -80%): after resurfacing he waits less before the next attack; where he turns to Fox
 *  after resurfacing he turns as much faster, and the shorter wait never starts his attack before he faces Fox
 *  the arm attack with the bouncing fire (a fire arc out of the lava, gActors[6]) makes 2 arcs: the usual one
 *  and one aimed at Fox; Hard 4: the usual one, one aimed at Fox, two more towards Fox with a wider spread
 * ------------------------------------------------------------------------------------------------ */

#define SF_MAX_ARCS 3
static s32 sArcs[SF_MAX_ARCS]; // actor slots of the extra fire arcs (-1: none)
static bool sArcAims[SF_MAX_ARCS];

void SFModBoss_VulkainCooldown(void* bossPtr) {
    // the countdown events of the dive states happen at these values (don't skip them)
    static const s16 sKeys[] = { 220, 210, 150, 108, 100, 80, 50, 0 };
    Boss* b = (Boss*) bossPtr;
    s32 extra;
    s32 k;

    if (!SFModBoss_On() || (b->state != 1)) {
        return;
    }
    if (b->swork[0] == 2) {
        f32 off = fmodf(b->obj.rot.y, 360.0f);

        if (off < 0.0f) {
            off += 360.0f;
        }
        if (MIN(off, 360.0f - off) > 15.0f) {
            return; // the dive to the front: not facing Fox (yaw 0) yet, the original pace
        }
    }
    extra = SFModGame_Hard() ? 4 : 1;
    while ((extra-- > 0) && (b->swork[11] > 0)) {
        for (k = 0; k < ARRAY_COUNT(sKeys); k++) {
            if (b->swork[11] == sKeys[k]) {
                return;
            }
        }
        b->swork[11]--;
    }
}

void SFModBoss_VulkainTurn(void* bossPtr, float yaw) {
    Boss* b = (Boss*) bossPtr;
    s32 extra;

    if (!SFModBoss_On()) {
        return;
    }
    for (extra = SFModGame_Hard() ? 4 : 1; extra > 0; extra--) {
        Math_SmoothStepToAngle(&b->obj.rot.y, yaw, 1.0f, 1.5f, 1.0f);
    }
    if (sBossDebug && (b->swork[11] == 150)) {
        printf("[SFBoss] Solar: dive attack starts facing %.0f\n", b->obj.rot.y);
        fflush(stdout);
    }
}

static void SFModBoss_SpawnArc(s32 n, f32 x, f32 z, f32 yaw, bool aim) {
    s32 i;

    for (i = 11; i < ARRAY_COUNT(gActors); i++) {
        Actor* a = &gActors[i];

        if (a->obj.status != OBJ_FREE) {
            continue;
        }
        Actor_Initialize(a);
        a->obj.status = OBJ_ACTIVE;
        a->obj.id = OBJ_ACTOR_SO_PROMINENCE;
        Object_SetInfo(&a->info, a->obj.id);
        a->state = 0;
        a->obj.pos.x = x;
        a->obj.pos.y = -2.0f;
        a->obj.pos.z = z;
        a->obj.rot.y = yaw;
        a->timer_0BC = n * 3; // (not all in the same frame)
        a->timer_0BE = 50;
        a->counter_04E = 0;
        Object_SetSfxSourceToPos(a->sfxSource, &a->obj.pos);
        sArcs[n] = i;
        sArcAims[n] = aim;
        return;
    }
}

void SFModBoss_VulkainFireArcs(float x, float z) {
    f32 toFox;
    s32 n;

    if (!SFModBoss_On()) {
        return;
    }
    toFox = Math_RadToDeg(Math_Atan2F(gPlayer[0].pos.x - x, gPlayer[0].trueZpos - z));
    for (n = 0; n < SF_MAX_ARCS; n++) {
        sArcs[n] = -1;
    }
    SFModBoss_SpawnArc(0, x, z, toFox, true);
    if (SFModGame_Hard()) {
        SFModBoss_SpawnArc(1, x - 150.0f, z, toFox + 20.0f + SFModBoss_RandF() * 25.0f, false);
        SFModBoss_SpawnArc(2, x + 150.0f, z, toFox - 20.0f - SFModBoss_RandF() * 25.0f, false);
    }
}

static void SFModBoss_SolarUpdate(void) {
    bool mainArc = (gActors[6].obj.status == OBJ_ACTIVE) && (gActors[6].obj.id == OBJ_ACTOR_SO_PROMINENCE);
    s32 n;

    if (sBossDebug && ((gGameFrameCount % 30) == 0) && (gBosses[0].obj.id == OBJ_BOSS_SO_VULKAIN)) {
        printf("[SFBoss] Solar: action %d/%d state %d count %d, arc %d, extra %d %d %d\n", gBosses[0].swork[0],
               gBosses[0].swork[1], gBosses[0].state, gBosses[0].swork[11], mainArc, sArcs[0], sArcs[1], sArcs[2]);
        fflush(stdout);
    }

    for (n = 0; n < SF_MAX_ARCS; n++) {
        Actor* a;

        if (sArcs[n] < 0) {
            continue;
        }
        a = &gActors[sArcs[n]];
        if ((a->obj.status != OBJ_ACTIVE) || (a->obj.id != OBJ_ACTOR_SO_PROMINENCE)) {
            sArcs[n] = -1;
            continue;
        }
        if (!mainArc) {
            // the extra arcs end with the usual one
            Object_Kill(&a->obj, a->sfxSource);
            sArcs[n] = -1;
        } else if (sArcAims[n]) {
            // like the usual one, it follows Fox
            Math_SmoothStepToF(&a->obj.pos.x, gPlayer[0].pos.x, 0.1f, 10.0f, 0.1f);
            a->obj.rot.y = Math_RadToDeg(Math_Atan2F(gPlayer[0].pos.x - a->obj.pos.x, gPlayer[0].trueZpos - a->obj.pos.z));
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * Macbeth: the boss robot on the train (OBJ_ACTOR_207, an actor and not a boss object)
 *  the spear attack (the spears stick in the ground like pillars) shoots 50% (Hard 100%) more spears: a second
 *  row a bit to the side and farther ahead (Medium: every second place of the first row). Hard: 20% of the
 *  spears come down lying, anywhere between the ground and the height the Landmaster can hover at
 *  attack cooldown -25% (Hard -50%); bombs twice as fast and twice (Hard three times) as many
 * MaSpear: iwork[1] its place in the pattern (always < 10), iwork[20] the mod's flags, fwork[20]/[21] the extra
 * row's x/z shift, fwork[22] the lying spear's height above the ground
 * ------------------------------------------------------------------------------------------------ */

#define SF_SPEAR_EXTRA 1
#define SF_SPEAR_LYING 2

static u32 sLyingSpears; // bit n: spear n of the current volley comes down lying

bool SFModBoss_MacbethAttackNow(int32_t mask) {
    // the boss attacks when the frame counter is a multiple of mask + 1 (usually 256)
    u32 period = (u32) mask + 1;

    if (SFModBoss_On()) {
        period = (u32) (period * SFModBoss_Pick(1.0f, 0.75f, 0.5f) + 0.5f);
        if (period < 1) {
            period = 1;
        }
    }
    return ((u32) gGameFrameCount % period) == 0;
}

int32_t SFModBoss_MacbethBombMask(int32_t mask) {
    // a bomb every (mask + 1) frames: half the time
    if (!SFModBoss_On()) {
        return mask;
    }
    mask = (mask + 1) / 2 - 1;
    return (mask < 0) ? 0 : mask;
}

int32_t SFModBoss_MacbethBombCount(int32_t count) {
    if (!SFModBoss_On()) {
        return count;
    }
    return count * (SFModGame_Hard() ? 3 : 2);
}

int32_t SFModBoss_MacbethSpears(int32_t count) {
    if (!SFModBoss_On()) {
        return count;
    }
    return SFModGame_Hard() ? (count * 2) : (count + count / 2);
}

void SFModBoss_MacbethSpearVolley(void) {
    s32 total = SFModBoss_MacbethSpears(10);
    s32 lying;

    sLyingSpears = 0;
    if (SFModBoss_On() && SFModGame_Hard()) {
        // exactly 20% of them
        lying = total / 5;
        while (lying > 0) {
            s32 n = SFModBoss_Rand() % total;

            if (!(sLyingSpears & (1u << n))) {
                sLyingSpears |= 1u << n;
                lying--;
            }
        }
    }
    if (sBossDebug) {
        printf("[SFBoss] frame %d: Macbeth spears %d, lying %08X\n", gGameFrameCount, total, sLyingSpears);
        fflush(stdout);
    }
}

void SFModBoss_MacbethSpearSetup(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 n = a->iwork[1]; // its number in the volley

    a->iwork[20] = 0;
    a->fwork[20] = a->fwork[21] = a->fwork[22] = 0.0f;
    if (n >= 10) {
        s32 extras = SFModBoss_MacbethSpears(10) - 10;
        s32 k = n - 10;

        // the second row: Medium every second place of the pattern, Hard all of them
        a->iwork[1] = ((extras <= 5) ? (k * 2) : k) % 10;
        a->iwork[20] |= SF_SPEAR_EXTRA;
        a->fwork[20] = 50.0f;
        a->fwork[21] = 400.0f;
    }
    if ((n < 32) && (sLyingSpears & (1u << n))) {
        a->iwork[20] |= SF_SPEAR_LYING;
        // its middle: from lying on the ground up to the Landmaster's hover height (about 380 above the ground)
        a->fwork[22] = 25.0f + SFModBoss_RandF() * 355.0f;
    }
}

float SFModBoss_MacbethSpearX(void* actorPtr, float x) {
    return x + ((Actor*) actorPtr)->fwork[20];
}

float SFModBoss_MacbethSpearZ(void* actorPtr, float z) {
    return z + ((Actor*) actorPtr)->fwork[21];
}

float SFModBoss_MacbethSpearRotZ(void* actorPtr, float rotZ) {
    Actor* a = (Actor*) actorPtr;

    if (a->iwork[20] & SF_SPEAR_LYING) {
        // from upside down (+-180) to lying (+-90) instead of standing (0); the hitbox turns with it
        return ((a->obj.rot.z < 0.0f) ? -90.0f : 90.0f) + rotZ;
    }
    return rotZ;
}

float SFModBoss_MacbethSpearStickY(void* actorPtr, float y) {
    Actor* a = (Actor*) actorPtr;

    if (a->iwork[20] & SF_SPEAR_LYING) {
        return gGroundHeight + a->fwork[22];
    }
    return y;
}

bool SFModBoss_MacbethSpearExplode(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 i;

    if (!(a->iwork[20] & SF_SPEAR_LYING)) {
        return false;
    }
    for (i = 0; i < 4; i++) {
        func_effect_8007D2C8(a->obj.pos.x - 300.0f + i * 200.0f, a->obj.pos.y + SFModBoss_RandCentered(20.0f),
                             a->obj.pos.z, (i < 2) ? 8.0f : 7.0f);
    }
    return true;
}

// fox_ma.c
extern s16 D_i5_801BE320[35];

static void SFModBoss_MacbethUpdate(void) {
    static s32 sLastState = -1;
    static bool sTestArmsDone = false;
    s32 spears = 0;
    s32 lying = 0;
    s32 bombs = 0;
    s32 boss = -1;
    s32 i;

    // tests only: SFMOD_TEST_PHASE=2 takes the boss's arms away when the fight starts (the bomb attacks)
    if ((SFModBoss_TestPhase() == 2) && !sTestArmsDone && (D_i5_801BE320[16] != 0)) {
        sTestArmsDone = true;
        D_i5_801BE320[9] = 0;
        D_i5_801BE320[10] = 0;
    }
    // tests only: SFMOD_TEST_PHASE=3: no grab attacks (the spear attack whenever it can)
    if ((SFModBoss_TestPhase() == 3) && (D_i5_801BE320[16] != 0)) {
        D_i5_801BE320[26] = 0;
    }
    // tests only: after a test jump (SFMOD_TEST_JUMP_OBJ) the boss doesn't notice where it is: start it
    if ((SFModBoss_TestPhase() >= 1) && (gPlayer[0].trueZpos < -100500.0f)) {
        for (i = 0; i < ARRAY_COUNT(gActors); i++) {
            if ((gActors[i].obj.status == OBJ_ACTIVE) && (gActors[i].obj.id == OBJ_ACTOR_207) &&
                (gActors[i].state == 0) && (gActors[i].iwork[1] == 0) &&
                (fabsf(gActors[i].obj.pos.z - gPlayer[0].trueZpos) < 2500.0f)) {
                gActors[i].iwork[1] = 1;
            }
        }
    }
    if (!sBossDebug) {
        return;
    }
    for (i = 0; i < ARRAY_COUNT(gActors); i++) {
        Actor* a = &gActors[i];

        if (a->obj.status == OBJ_FREE) {
            continue;
        }
        if (a->obj.id == OBJ_ACTOR_MA_SPEAR) {
            spears++;
            if (a->iwork[20] & SF_SPEAR_LYING) {
                lying++;
            }
        } else if (a->obj.id == OBJ_ACTOR_MA_BOMBDROP) {
            bombs++;
        } else if (a->obj.id == OBJ_ACTOR_207) {
            boss = i;
        }
    }
    if ((boss >= 0) && ((gActors[boss].state != sLastState) || ((gGameFrameCount % 60) == 0))) {
        Actor* b = &gActors[boss];

        if (b->state != sLastState) {
            printf("[SFBoss] frame %d: Macbeth boss state %d -> %d\n", gGameFrameCount, sLastState, b->state);
        }
        sLastState = b->state;
        printf("[SFBoss] frame %d: Macbeth boss state %d pos %.0f %.0f %.0f, fox %.0f %.0f %.0f ground %.0f, "
               "spears %d (lying %d) bombs %d\n",
               gGameFrameCount, b->state, b->obj.pos.x, b->obj.pos.y, b->obj.pos.z, gPlayer[0].pos.x, gPlayer[0].pos.y,
               gPlayer[0].trueZpos, gGroundHeight, spears, lying, bombs);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------------------------------------------
 * Zoness: Sarumarine
 *  both side cannons fire 2 (Hard 3) grey balls instead of 1 and launch 2 (Hard 3) explosive barrels instead of 1;
 *  the extra ones with a wider spread
 *  the anchor (the spiked ball on the chain, gActors[1]) is also launched at Fox every 5-10 s, whatever the boss
 *  is doing; the pause starts when it's back. Hard: it flies and is pulled back 50% faster
 *  last phase: the pause between the fire bursts -50% (Hard: none)
 * The anchor's iwork[10]: frames until the mod launches it (0: no pause running)
 * ------------------------------------------------------------------------------------------------ */

int32_t SFModBoss_ZonessShots(void) {
    return SFModBoss_On() ? (s32) SFModBoss_Pick(1.0f, 2.0f, 3.0f) : 1;
}

float SFModBoss_ZonessSpread(int32_t n, float minAngle, float maxAngle) {
    static f32 sSide = 1.0f;
    f32 angle = minAngle + SFModBoss_RandF() * (maxAngle - minAngle);

    // the first extra one to a random side, the second one to the other side
    if (n <= 1) {
        sSide = (SFModBoss_Rand() & 1) ? 1.0f : -1.0f;
        return sSide * angle;
    }
    return -sSide * angle;
}

int32_t SFModBoss_ZonessFirePause(int32_t frames) {
    if (!SFModBoss_On()) {
        return frames;
    }
    return SFModGame_Hard() ? 0 : (frames / 2);
}

bool SFModBoss_ZonessAnchorDue(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    Boss* b = &gBosses[0];

    if (!SFModBoss_On() || (b->obj.status != OBJ_ACTIVE) || (b->obj.id != OBJ_BOSS_ZO_SARUMARINE)) {
        return false;
    }
    // not while it comes up at the start, and not when it's beaten
    if ((b->state < 1) || (b->state == 6) || (b->state == 7)) {
        a->iwork[10] = 0;
        return false;
    }
    if (a->iwork[10] == 0) {
        a->iwork[10] = 150 + (SFModBoss_Rand() % 151); // 5-10 s
        return false;
    }
    a->iwork[10]--;
    if (a->iwork[10] > 0) {
        return false;
    }
    SFModBoss_Log("Zoness: the anchor is launched");
    return true;
}

float SFModBoss_ZonessAnchorSpeed(float speed) {
    return (SFModBoss_On() && SFModGame_Hard()) ? (speed * 1.5f) : speed;
}

int32_t SFModBoss_ZonessAnchorFlight(int32_t frames) {
    // the same distance at the higher speed
    return (SFModBoss_On() && SFModGame_Hard()) ? (s32) (frames / 1.5f + 0.5f) : frames;
}

static void SFModBoss_ZonessUpdate(void) {
    Actor* anchor = &gActors[1];

    // while the anchor is out, no pause runs (a new one starts when it's back)
    if ((anchor->obj.status == OBJ_ACTIVE) && (anchor->obj.id == OBJ_ACTOR_SPIKEBALL) && (anchor->state != 0)) {
        anchor->iwork[10] = 0;
    }
    if (sBossDebug && ((gGameFrameCount % 30) == 0) && (gBosses[0].obj.id == OBJ_BOSS_ZO_SARUMARINE)) {
        s32 balls = 0;
        s32 mines = 0;
        s32 i;

        for (i = 0; i < ARRAY_COUNT(gActors); i++) {
            if (gActors[i].obj.status == OBJ_FREE) {
                continue;
            }
            if (gActors[i].obj.id == OBJ_ACTOR_ZO_BALL) {
                balls++;
            } else if (gActors[i].obj.id == OBJ_ACTOR_ZO_MINE) {
                mines++;
            }
        }
        printf("[SFBoss] Zoness: boss state %d health %d, anchor state %d pause %d, balls %d, barrels %d\n",
               gBosses[0].state, gBosses[0].health, anchor->state, (s32) anchor->iwork[10], balls, mines);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------------------------------------------
 * Area 6: Gorgon
 *  tentacle attacks with 2 (Hard 3) tentacles at the same time instead of one
 *  the ring of rockets is a ring of fighters (they shoot at Fox and try to ram him) from the start of the fight
 *  (originally only in the last round)
 *  the energy balls turn 50% (Hard 75%) faster for a second after a hit; the rainbow laser lasts 50% (Hard 100%)
 *  longer
 *  Hard: while the energy balls can be shot, every hit that misses them charges a counter attack like Meteo's boss
 *  (8 hits: three energy shots at Fox); when the balls are gone, the charge is gone too
 * ------------------------------------------------------------------------------------------------ */

// fox_me.c
extern void Meteo_Effect370_Spawn1(f32 x, f32 y, f32 z, f32 zRot);
extern void Meteo_Effect370_Spawn2(f32 x, f32 y, f32 z, f32 zRot);

static s32 sGorgonBoost;  // frames of the energy balls' speed boost left
static s32 sGorgonCharge; // Hard: the counter attack's charge (it fires at 255)
static s32 sGorgonPitch;
static f32 sGorgonSfx[3];

int32_t SFModBoss_GorgonTentacles(void) {
    return SFModBoss_On() ? (s32) SFModBoss_Pick(1.0f, 2.0f, 3.0f) : 1;
}

int32_t SFModBoss_GorgonFighters(int32_t eventType) {
    // the homing missile actor with event type 1 is the fighter (it fires every second)
    return SFModBoss_On() ? 1 : eventType;
}

void SFModBoss_GorgonBallHit(void) {
    if (SFModBoss_On()) {
        sGorgonBoost = 30;
    }
}

float SFModBoss_GorgonBallSpeed(float speed) {
    if (SFModBoss_On() && (sGorgonBoost > 0)) {
        return speed * SFModBoss_Pick(1.0f, 1.5f, 1.75f);
    }
    return speed;
}

int32_t SFModBoss_GorgonLaserTime(int32_t frames) {
    return SFModBoss_On() ? (s32) (frames * SFModBoss_Pick(1.0f, 1.5f, 2.0f)) : frames;
}

void SFModBoss_GorgonHit(void* bossPtr, bool ballPhase) {
    Boss* b = (Boss*) bossPtr;
    s32 i;

    if (!SFModBoss_On() || !SFModGame_Hard() || !ballPhase || (b->dmgType != DMG_BEAM) ||
        ((b->dmgPart >= 4) && (b->dmgPart <= 6))) {
        return;
    }
    sGorgonSfx[0] = b->obj.pos.x;
    sGorgonSfx[1] = b->obj.pos.y;
    sGorgonSfx[2] = b->obj.pos.z;
    sGorgonCharge += 32;
    Audio_SetTransposeAndPlaySfx(sGorgonSfx, NA_SE_EN_GRN_BEAM_CHARGE, sGorgonPitch);
    if (++sGorgonPitch > 7) {
        sGorgonPitch = 7;
    }
    if (sGorgonCharge < 255) {
        return;
    }
    sGorgonCharge = 0;
    sGorgonPitch = 0;
    Audio_KillSfxBySource(sGorgonSfx);
    // three of Meteo's energy shots out of the boss's front, aimed at Fox
    for (i = 0; i < 3; i++) {
        f32 x = b->obj.pos.x + (i - 1) * 250.0f;
        f32 y = b->obj.pos.y + ((i == 1) ? 200.0f : -100.0f);
        f32 z = b->obj.pos.z + 300.0f;

        if (i == 0) {
            Meteo_Effect370_Spawn2(x, y, z, 0.0f);
        } else {
            Meteo_Effect370_Spawn1(x, y, z, 0.0f);
        }
    }
    SFModBoss_MeteoCounterFired();
    SFModBoss_Log("Area 6: counter attack");
}

static void SFModBoss_Area6Update(void) {
    Boss* b = &gBosses[0];

    if ((b->obj.status != OBJ_ACTIVE) || (b->obj.id != OBJ_BOSS_A6_GORGON)) {
        sGorgonBoost = sGorgonCharge = sGorgonPitch = 0;
        return;
    }
    if (sGorgonBoost > 0) {
        sGorgonBoost--;
    }
    if ((SFModBoss_TestPhase() == 2) && (sGorgonCharge >= 64) && (b->swork[25] != 0) && (b->fwork[0] > 5.0f)) {
        s32 ball;

        // tests only: hits on the energy balls that are still up
        for (ball = 0; ball < 3; ball++) {
            if (b->swork[15 + ball] != 0) {
                b->dmgType = DMG_BEAM;
                b->dmgPart = 4 + ball;
                b->damage = 20;
                break;
            }
        }
    }
    if ((sGorgonCharge != 0) && (b->swork[15] == 0) && (b->swork[16] == 0) && (b->swork[17] == 0)) {
        // all the energy balls are down: the counter attack is off until the next ones
        sGorgonCharge = sGorgonPitch = 0;
        Audio_KillSfxBySource(sGorgonSfx);
        SFModBoss_Log("Area 6: balls down, charge cleared");
    }
    if (sBossDebug && ((gGameFrameCount % 30) == 0)) {
        s32 fighters = 0;
        s32 rockets = 0;
        s32 i;

        for (i = 0; i < ARRAY_COUNT(gActors); i++) {
            if ((gActors[i].obj.status == OBJ_ACTIVE) && (gActors[i].obj.id == OBJ_ACTOR_MISSILE_SEEK_PLAYER)) {
                if (gActors[i].eventType == 1) {
                    fighters++;
                } else {
                    rockets++;
                }
            }
        }
        printf("[SFBoss] Area 6: state %d health %d balls %d/%d/%d round %d cover %.0f arms %d %d %d, fighters %d "
               "rockets %d boost %d charge %d\n",
               b->state, b->health, b->swork[15], b->swork[16], b->swork[17], b->swork[25], b->fwork[0], b->swork[18],
               b->swork[19], b->swork[20], fighters, rockets, sGorgonBoost, sGorgonCharge);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------------------------------------------
 * Aquas: Bacoon - all the projectiles it spawns (the pearls from its two guns) +50% (Hard +100%)
 * ------------------------------------------------------------------------------------------------ */

int32_t SFModBoss_BacoonPearls(int32_t count) {
    if (!SFModBoss_On()) {
        return count;
    }
    count = (s32) (count * SFModBoss_Pick(1.0f, 1.5f, 2.0f) + 0.5f);
    // leave room in the actor list for the rest of the fight
    count = (count > 48) ? 48 : count;
    if (sBossDebug) {
        printf("[SFBoss] frame %d: Aquas: %d pearls\n", gGameFrameCount, count);
        fflush(stdout);
    }
    return count;
}

/* ------------------------------------------------------------------------------------------------
 * Titania: Goras
 *  the spin attack spins twice (Hard three times), the second spin 25-50% faster, Hard the third one another
 *  10-50% faster (random each time)
 *  the arms fire twice (Hard three times) as fast: every shot becomes 2 (3) shots, a frame apart
 *  the body parts regenerate 25% (Hard 50%) faster: the whole cycle from the last part shot off (the heart
 *  opens, stays open, closes, the parts fly back) takes 1/1.25 (1/1.5) of the time
 * ------------------------------------------------------------------------------------------------ */

static s32 sGorasSpins;      // spins done in this attack
static f32 sGorasSpinSpeed;  // the current spin's speed (1: the original)
static f32 sGorasSpinFrames; // extra animation frames owed

bool SFModBoss_GorasFireFrame(int32_t animFrame, int32_t fireFrame) {
    s32 shots = SFModBoss_On() ? (s32) SFModBoss_Pick(1.0f, 2.0f, 3.0f) : 1;

    // the original firing frames are at least 3 apart, so the extra shots never meet the next one
    return (animFrame >= fireFrame) && (animFrame < fireFrame + shots);
}

int32_t SFModBoss_GorasRegen(int32_t frames) {
    if (!SFModBoss_On()) {
        return frames;
    }
    return (s32) (frames / SFModBoss_Pick(1.0f, 1.25f, 1.5f) + 0.5f);
}

float SFModBoss_GorasRegenSpeed(float speed) {
    return SFModBoss_On() ? (speed * SFModBoss_Pick(1.0f, 1.25f, 1.5f)) : speed;
}

void SFModBoss_GorasSpin(void* bossPtr) {
    // the spin: animation frames 38-140 (one turn); state 12's animation frame was just advanced
    Boss* b = (Boss*) bossPtr;
    s32 spins;

    if (!SFModBoss_On()) {
        return;
    }
    if (b->animFrame <= 1) {
        sGorasSpins = 0;
        sGorasSpinSpeed = 1.0f;
        sGorasSpinFrames = 0.0f;
        return;
    }
    if ((b->animFrame > 38) && (b->animFrame < 141)) {
        sGorasSpinFrames += sGorasSpinSpeed - 1.0f;
        while ((sGorasSpinFrames >= 1.0f) && (b->animFrame < 140)) {
            b->animFrame++;
            sGorasSpinFrames -= 1.0f;
        }
    }
    spins = (s32) SFModBoss_Pick(1.0f, 2.0f, 3.0f);
    if ((b->animFrame >= 141) && (sGorasSpins + 1 < spins)) {
        // once more around, faster
        sGorasSpins++;
        b->animFrame = 38 + (b->animFrame - 141);
        if (sGorasSpins == 1) {
            sGorasSpinSpeed = 1.25f + SFModBoss_RandF() * 0.25f;
        } else {
            sGorasSpinSpeed *= 1.1f + SFModBoss_RandF() * 0.4f;
        }
        if (sBossDebug) {
            printf("[SFBoss] frame %d: Titania: spin %d at %.2f\n", gGameFrameCount, sGorasSpins + 1, sGorasSpinSpeed);
            fflush(stdout);
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * Venom 1: the running boss (Golemech) in the temple tunnel
 *  the monkey statues on the sides of the tunnel are 10% (Hard 20%) larger (hitbox too)
 *  50% (Hard 100%) more pillars that fall over when the boss jumps, and all of them tall: the short ones are tall
 *  ones, and Medium every second, Hard every pillar gets a twin halfway to its neighbor behind it
 * ------------------------------------------------------------------------------------------------ */

static f32 sVe1StatueHitbox[40];
static f32 sVe1StatueHitboxScale;
static s32 sVe1Pillars;

// copy a hitbox (count, then boxes of 6 values, rotated ones led by the marker and 3 angles) scaled by s
static bool SFModBoss_ScaleHitbox(const f32* src, f32* dst, s32 maxFloats, f32 s) {
    s32 count = (s32) src[0];
    s32 i = 1;
    s32 b;
    s32 k;

    dst[0] = src[0];
    for (b = 0; b < count; b++) {
        if (src[i] == HITBOX_ROTATED) {
            if (i + 10 > maxFloats) {
                return false;
            }
            for (k = 0; k < 4; k++) {
                dst[i + k] = src[i + k];
            }
            i += 4;
        }
        if (i + 6 > maxFloats) {
            return false;
        }
        for (k = 0; k < 6; k++) {
            dst[i + k] = src[i + k] * s;
        }
        i += 6;
    }
    return true;
}

static void SFModBoss_EscapeStatueInit(Actor* a);

void SFModBoss_Ve1StatueInit(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    f32 s;

    if (!SFModBoss_On()) {
        return;
    }
    if (gCurrentLevel == LEVEL_VENOM_ANDROSS) {
        SFModBoss_EscapeStatueInit(a); // the statues the mod puts into the escape tunnel
        return;
    }
    if (gCurrentLevel != LEVEL_VENOM_1) {
        return;
    }
    s = SFModBoss_Pick(1.0f, 1.1f, 1.2f);
    // scaled around the origin 488 above its feet: the feet stay on the floor
    a->fwork[20] = s;
    a->obj.pos.y += 488.0f * (s - 1.0f);
    if (sVe1StatueHitboxScale != s) {
        f32* original = (f32*) a->info.hitbox;

        if ((original == NULL) || !SFModBoss_ScaleHitbox(original, sVe1StatueHitbox, ARRAY_COUNT(sVe1StatueHitbox), s)) {
            return;
        }
        sVe1StatueHitboxScale = s;
    }
    // (the statues' update writes the arms' angles into the hitbox they use)
    a->info.hitbox = sVe1StatueHitbox;
}

void SFModBoss_Ve1PillarInit(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    Actor* prev = NULL;
    f32 prevDz = 3000.0f;
    s32 i;

    if (!SFModBoss_On() || (gCurrentLevel != LEVEL_VENOM_1)) {
        return;
    }
    if (a->obj.id == OBJ_ACTOR_VE1_PILLAR_2) {
        // the short pillar (the tall one's model at half height) becomes a tall one
        a->obj.id = OBJ_ACTOR_VE1_PILLAR_3;
        Object_SetInfo(&a->info, a->obj.id);
    }
    if (a->iwork[10] != 0) {
        return; // a twin
    }
    sVe1Pillars++;
    if (!SFModGame_Hard() && (sVe1Pillars % 2)) {
        return;
    }
    // the nearest pillar behind it (either side: the twin lies between it and that one)
    for (i = 0; i < ARRAY_COUNT(gActors); i++) {
        Actor* b = &gActors[i];
        f32 dz;

        if ((b == a) || (b->obj.status == OBJ_FREE) || (b->iwork[10] != 0) ||
            ((b->obj.id != OBJ_ACTOR_VE1_PILLAR_2) && (b->obj.id != OBJ_ACTOR_VE1_PILLAR_3))) {
            continue;
        }
        dz = b->obj.pos.z - a->obj.pos.z;
        if ((dz > 200.0f) && (dz < prevDz)) {
            prevDz = dz;
            prev = b;
        }
    }
    if (prev == NULL) {
        return;
    }
    for (i = 0; i < ARRAY_COUNT(gActors); i++) {
        Actor* t = &gActors[i];

        if (t->obj.status != OBJ_FREE) {
            continue;
        }
        Actor_Initialize(t);
        t->obj.status = OBJ_ACTIVE;
        t->obj.id = OBJ_ACTOR_VE1_PILLAR_3;
        t->obj.pos.x = a->obj.pos.x;
        t->obj.pos.y = a->obj.pos.y;
        t->obj.pos.z = a->obj.pos.z + prevDz * 0.5f;
        t->obj.rot.y = a->obj.rot.y;
        t->iwork[0] = a->iwork[0]; // its delay when it falls
        t->iwork[10] = 1;
        Object_SetInfo(&t->info, t->obj.id);
        Object_SetSfxSourceToPos(t->sfxSource, &t->obj.pos);
        break;
    }
}

static void SFModBoss_Venom1Update(void) {
    s32 pillars = 0;
    s32 twins = 0;
    s32 falling = 0;
    s32 statues = 0;
    s32 i;

    if (!sBossDebug || ((gGameFrameCount % 60) != 0)) {
        return;
    }
    for (i = 0; i < ARRAY_COUNT(gActors); i++) {
        Actor* a = &gActors[i];

        if (a->obj.status == OBJ_FREE) {
            continue;
        }
        if ((a->obj.id == OBJ_ACTOR_VE1_PILLAR_2) || (a->obj.id == OBJ_ACTOR_VE1_PILLAR_3)) {
            pillars++;
            twins += (a->iwork[10] != 0);
            falling += (a->state != 0);
        } else if (a->obj.id == OBJ_ACTOR_VE1_MONKEY_STATUE) {
            statues++;
        }
    }
    printf("[SFBoss] Venom 1: boss state %d z %.0f, fox z %.0f, pillars %d (twins %d, falling %d), statues %d\n",
           gBosses[0].state, gBosses[0].obj.pos.z, gPlayer[0].trueZpos, pillars, twins, falling, statues);
    fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------
 * Venom 2: the fight against Star Wolf (before Andross)
 *  regular enemy fighters (AI level 7, like all regular all-range enemies) attack Fox and the team; each one
 *  comes back 30 s after it is shot down. Hard: also 4 tough fighters (Star Wolf's stats)
 *  come with Star Wolf; they don't come back, and they needn't be shot down to go on to Andross
 * ------------------------------------------------------------------------------------------------ */

#define SF_VE2_REGULARS 6

static bool sVe2Started;
static s32 sVe2Regular[SF_VE2_REGULARS];  // actor slot of each regular fighter (-1: none)
static s32 sVe2Respawn[SF_VE2_REGULARS];  // frames until it comes back

static void SFModBoss_Ve2Spawn(s32 kind, s32 n) {
    Player* pl = &gPlayer[0];
    f32 angle = (SFModBoss_RandF() * 360.0f) * M_DTOR;
    Actor* a = SFModBoss_SpawnFighter(kind, pl->pos.x + sinf(angle) * 7000.0f, 1500.0f + SFModBoss_RandF() * 1500.0f,
                                      pl->pos.z + cosf(angle) * 7000.0f, angle / M_DTOR + 180.0f,
                                      SFModBoss_FighterTarget(n));

    if ((a != NULL) && (kind == SFFIGHTER_REGULAR) && (n < SF_VE2_REGULARS)) {
        sVe2Regular[n] = (s32) (a - gActors);
    }
}

static void SFModBoss_Venom2Update(void) {
    Player* pl = &gPlayer[0];
    s32 i;

    if ((gLevelMode != LEVELMODE_ALL_RANGE) || (pl->state == PLAYERSTATE_LEVEL_COMPLETE) ||
        (pl->state == PLAYERSTATE_DOWN)) {
        if (sVe2Started) {
            // the fight is over: the fighters leave
            for (i = AI360_ENEMY; i < SFFIGHTER_SLOTS; i++) {
                if ((gActors[i].obj.status == OBJ_ACTIVE) && SFModBoss_IsFighter(&gActors[i])) {
                    Object_Kill(&gActors[i].obj, gActors[i].sfxSource);
                }
            }
        }
        sVe2Started = false;
        return;
    }
    if (!sVe2Started) {
        // once Star Wolf is there and Fox flies again
        if ((gActors[AI360_WOLF].obj.status != OBJ_ACTIVE) || (gActors[AI360_WOLF].obj.id != OBJ_ACTOR_ALLRANGE) ||
            (pl->state != PLAYERSTATE_ACTIVE) || (gActors[0].state != 2)) { // (2: STATE360_2, the fight is on)
            return;
        }
        sVe2Started = true;
        for (i = 0; i < SF_VE2_REGULARS; i++) {
            sVe2Regular[i] = -1;
            sVe2Respawn[i] = 0;
            SFModBoss_Ve2Spawn(SFFIGHTER_REGULAR, i);
        }
        if (SFModGame_Hard()) {
            for (i = 0; i < 4; i++) {
                SFModBoss_Ve2Spawn(SFFIGHTER_TOUGH, i);
            }
        }
        SFModBoss_Log("Venom 2: the fighters come");
        return;
    }
    for (i = 0; i < SF_VE2_REGULARS; i++) {
        s32 slot = sVe2Regular[i];
        bool alive = (slot >= 0) && (gActors[slot].obj.status == OBJ_ACTIVE) &&
                     (SFModBoss_FighterKind(&gActors[slot]) == SFFIGHTER_REGULAR);

        if (alive) {
            continue;
        }
        if (sVe2Respawn[i] == 0) {
            sVe2Respawn[i] = 30 * 30; // 30 s
            sVe2Regular[i] = -1;
        } else if (--sVe2Respawn[i] == 0) {
            SFModBoss_Ve2Spawn(SFFIGHTER_REGULAR, i);
        }
    }
    if (sBossDebug && ((gGameFrameCount % 60) == 0)) {
        printf("[SFBoss] Venom 2: regulars %d tough %d, wolves %d %d %d %d, respawn %d %d %d %d %d %d\n",
               SFModBoss_CountFighters(SFFIGHTER_REGULAR), SFModBoss_CountFighters(SFFIGHTER_TOUGH),
               gActors[4].obj.status, gActors[5].obj.status, gActors[6].obj.status, gActors[7].obj.status,
               sVe2Respawn[0], sVe2Respawn[1], sVe2Respawn[2], sVe2Respawn[3], sVe2Respawn[4], sVe2Respawn[5]);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------------------------------------------
 * All-range missions (the regular enemies fly with AI level 7 there, see SFModGame_AILevel)
 *  Fortuna, Bolse: the regular enemies have twice the health; Hard twice as many of them (each one the level
 *  sends out gets a twin, in slots the level doesn't use)
 *  Katina: Hard the mothership sends out two enemies from each open hatch
 *  Sector Z: every missile comes from a random side (turned around the Great Fox; the level's checks of how close
 *  a missile is go along its way in). Hard: Star Wolf comes with the first missile, with their lines from Fortuna
 *  Bolse: Hard every 2 minutes a tough fighter (Star Wolf's stats) comes and guards the base:
 *  it circles it and goes for whoever comes close to it (Star Wolf always comes, SFModGame_StarWolfAlways)
 * ------------------------------------------------------------------------------------------------ */

// fox_360.c
extern void ActorAllRange_SpawnStarWolf(void);

#define SF_TWIN_MARK 0x7477u     // iwork[22] of an enemy's twin
#define SF_SIDE_DONE 0x5A31u     // iwork[22] of a Sector Z missile (and its escorts) sent from its side
#define SF_GUARD_CENTER 1000u    // iwork[21] of a fighter guarding Bolse's base
#define SF_SZ_MISSILE_FIRST 10   // Sector Z's missiles: actors 10-12, the first one's escorts 13-16
#define SF_SZ_MISSILES 3

static const s8 sFoTwinSlots[] = { 30, 31, 32, 33, 34, 35, 36, 37, 38, 39 }; // (10-19 the level's, 20-27 radars)
static const s8 sBoTwinSlots[] = { 25, 26, 27, 28, 29, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59 }; // (30-47 base)

static f32 sSzMissileAngle[SF_SZ_MISSILES]; // how far each was turned around the Great Fox
static s32 sSzMissileTime[SF_SZ_MISSILES];  // its flight time a frame ago (iwork[9])
static f32 sSzHitAngle;                     // the missile that set off the Great Fox's scene: its angle
static bool sSzHitTurned;
static s32 sSzWolfTimer;   // frames since Star Wolf came (Hard), 0: not yet
static bool sSzRobLater;   // ROB's lines after the first missile's scene come later (Star Wolf talks first)
static s32 sBoGuardTimer;
static s32 sBoPrevState = -1;

/* Sector Z: the missiles come in three waves (event timer 2000: the center one, 4000: left and center, 6000: right,
 * left and center), from (0 / -2000 / 2000, 0, 35000). Medium/Hard turn each one around the Great Fox by a random
 * angle; the angles are chosen at the start of the mission, so the radar can warn where the next missiles will come
 * from (every difficulty): 10 s before they come, and until they get into the radar's range (they start out of it). */
#define SF_SZ_WAVES 3
#define SF_SZ_WARN_FRAMES 300
static const s16 sSzWaveTime[SF_SZ_WAVES] = { 2000, 4000, 6000 };
static const u8 sSzWaveSlots[SF_SZ_WAVES] = { 1, 3, 7 }; // bit k: actor 10 + k (center, left, right)
static const Vec3f sSzStart[SF_SZ_MISSILES] = { { 0.0f, 0.0f, 35000.0f },
                                                 { -2000.0f, 0.0f, 35000.0f },
                                                 { 2000.0f, 0.0f, 35000.0f } };
static f32 sSzPlanned[SF_SZ_WAVES][SF_SZ_MISSILES]; // the angle of each wave's missiles
static bool sSzPlannedOk = false;
static s32 sSzPlanTimer = 0;

static void SFModBoss_SzPlan(void) {
    s32 w;
    s32 k;

    if (sSzPlannedOk && (gAllRangeEventTimer >= sSzPlanTimer)) {
        sSzPlanTimer = gAllRangeEventTimer;
        return;
    }
    // a new mission (or the event timer went back: a restart)
    for (w = 0; w < SF_SZ_WAVES; w++) {
        for (k = 0; k < SF_SZ_MISSILES; k++) {
            sSzPlanned[w][k] = SFModBoss_On() ? SFModBoss_RandF() * 360.0f : 0.0f;
        }
    }
    sSzPlannedOk = true;
    sSzPlanTimer = gAllRangeEventTimer;
}

static void SFModBoss_TurnAround(Vec3f* pos, Vec3f* c, f32 cs, f32 sn);

static s32 SFModBoss_SzWave(void) {
    return (gAllRangeEventTimer >= sSzWaveTime[2]) ? 2 : (gAllRangeEventTimer >= sSzWaveTime[1]) ? 1 : 0;
}

// the first actor slot the mod's fighters may take (the levels' own enemies and objects have fixed slots)
static s32 SFModBoss_FighterFirstSlot(void) {
    switch (gCurrentLevel) {
        case LEVEL_SECTOR_Z:
            return 33; // the missiles 10-12, their escorts and the enemies 13-32
        case LEVEL_BOLSE:
            return 48; // the enemies 10-29, the base's cannons and reactors 30-47
        default:
            return AI360_ENEMY;
    }
}

// the radar's warnings (HUD_RadarMarks_Update): where the next missiles come from, on the edge of the radar's range
// (range: the half size of the area it shows) when they are out of it; yaw: the radar mark's rotation
int32_t SFModBoss_SzRadarWarnings(void* posOut, float* yawOut, float range) {
    Vec3f* out = (Vec3f*) posOut;
    Vec3f* gf = &gBosses[0].obj.pos;
    f32 lim = range + 400.0f; // the radar draws what is closer than range + 1000
    s32 n = 0;
    s32 w;
    s32 k;

    if ((gCurrentLevel != LEVEL_SECTOR_Z) || (gLevelMode != LEVELMODE_ALL_RANGE) || gVersusMode ||
        (gPlayer[0].state == PLAYERSTATE_LEVEL_COMPLETE) || (gActors[0].obj.status != OBJ_ACTIVE)) {
        return 0;
    }
    SFModBoss_SzPlan();
    for (w = 0; w < SF_SZ_WAVES; w++) {
        s32 t = gAllRangeEventTimer - sSzWaveTime[w];

        if ((t < -SF_SZ_WARN_FRAMES) || ((w < SF_SZ_WAVES - 1) && (gAllRangeEventTimer >= sSzWaveTime[w + 1]))) {
            continue;
        }
        for (k = 0; k < SF_SZ_MISSILES; k++) {
            Actor* m = &gActors[SF_SZ_MISSILE_FIRST + k];
            Vec3f p;
            f32 dx;
            f32 dz;
            f32 s = 1.0f;

            if (!(sSzWaveSlots[w] & (1 << k))) {
                continue;
            }
            if (t >= 0) {
                // it came: only while the radar doesn't show it yet
                if ((m->obj.status == OBJ_FREE) || (m->obj.id != OBJ_ACTOR_ALLRANGE) || (m->aiType != AI360_MISSILE) ||
                    ((fabsf(m->obj.pos.x) < range + 1000.0f) && (fabsf(m->obj.pos.z) < range + 1000.0f))) {
                    continue;
                }
                p = m->obj.pos;
            } else {
                p = sSzStart[k];
                SFModBoss_TurnAround(&p, gf, cosf(sSzPlanned[w][k] * M_DTOR), sinf(sSzPlanned[w][k] * M_DTOR));
            }
            // onto the edge, on its way to the Great Fox
            dx = p.x - gf->x;
            dz = p.z - gf->z;
            if (fabsf(gf->x + dx) > lim) {
                s = MIN(s, (((dx > 0.0f) ? lim : -lim) - gf->x) / dx);
            }
            if (fabsf(gf->z + dz) > lim) {
                s = MIN(s, (((dz > 0.0f) ? lim : -lim) - gf->z) / dz);
            }
            out[n].x = gf->x + dx * s;
            out[n].y = p.y;
            out[n].z = gf->z + dz * s;
            yawOut[n] = Math_RadToDeg(Math_Atan2F(-dx, -dz)) + 180.0f;
            if (sBossDebug && (t == -SF_SZ_WARN_FRAMES + 1)) {
                printf("[SFBoss] frame %d: Sector Z: radar warning wave %d missile %d at %.0f %.0f (from %.0f %.0f)\n",
                       gGameFrameCount, w, k, out[n].x, out[n].z, p.x, p.z);
                fflush(stdout);
            }
            n++;
        }
    }
    return n;
}

void SFModBoss_TwinEnemy(void* actorPtr, int32_t cap) {
    Actor* src = (Actor*) actorPtr;
    const s8* slots;
    s32 n;
    s32 alive = 0;
    Actor* twin = NULL;
    s32 k;
    s32 times;

    if (!SFModBoss_On() || !SFModGame_Hard()) {
        return;
    }
    // (up to two at a time: twins shot down come back as fast as the level's own enemies)
    for (times = 0; times < 2; times++) {
        alive = 0;
        twin = NULL;
        switch (gCurrentLevel) {
            case LEVEL_FORTUNA:
                slots = sFoTwinSlots;
                n = ARRAY_COUNT(sFoTwinSlots);
                break;
            case LEVEL_BOLSE:
                slots = sBoTwinSlots;
                n = ARRAY_COUNT(sBoTwinSlots);
                break;
            default:
                return;
        }
        for (k = 0; k < n; k++) {
            Actor* a = &gActors[slots[k]];

            if (a->obj.status == OBJ_FREE) {
                if (twin == NULL) {
                    twin = a;
                }
            } else if ((a->obj.id == OBJ_ACTOR_ALLRANGE) && (a->iwork[22] == SF_TWIN_MARK)) {
                alive++;
            }
        }
        if ((twin == NULL) || (alive >= cap)) {
            return;
        }
        // the same enemy, a bit beside it and heading a bit apart
        *twin = *src;
        twin->aiType = (s16) (twin - gActors); // (an all-range enemy's aiType is its slot)
        twin->iwork[22] = SF_TWIN_MARK;
        twin->obj.pos.x += SFModBoss_RandCentered(600.0f);
        twin->obj.pos.z += SFModBoss_RandCentered(600.0f);
        twin->rot_0F4.y = fmodf(twin->rot_0F4.y + 360.0f + SFModBoss_RandCentered(40.0f), 360.0f);
        AUDIO_PLAY_SFX((gCurrentLevel == LEVEL_BOLSE) ? NA_SE_ARWING_ENGINE_FG : NA_SE_EN_ENGINE_01, twin->sfxSource,
                       4);
    }
}

// Fortuna: the bomb's countdown (from frame 7000 of the mission, 1:04.99 in the original, 33 frames a displayed
// second; the base blows up 2 s after it ran out) is 50% (Hard 100%) longer; everything after its start comes that
// much later
int32_t SFModBoss_FoBombDelay(void) {
    if (!SFModBoss_On()) {
        return 0;
    }
    return SFModGame_Hard() ? 65 * 33 : (65 * 33 + 1) / 2;
}

void SFModBoss_FoBombCountdown(int32_t* countdown) {
    if (!SFModBoss_On()) {
        return;
    }
    if (SFModGame_Hard()) {
        countdown[0] = 2; // 2:09.99
        countdown[1] = 9;
        countdown[2] = 99;
    } else {
        countdown[0] = 1; // 1:37.49
        countdown[1] = 37;
        countdown[2] = 49;
    }
}

int32_t SFModBoss_KatinaHatchEnemies(void) {
    return (SFModBoss_On() && SFModGame_Hard()) ? 2 : 1;
}

// is Fox (0) or the actor in the slot still in the fight?
static bool SFModBoss_TargetFlies(s32 t) {
    if (t == AI360_FOX) {
        return (gPlayer[0].state == PLAYERSTATE_ACTIVE) || (gPlayer[0].state == PLAYERSTATE_U_TURN);
    }
    return (t > 0) && (t < SFFIGHTER_SLOTS) && (gActors[t].obj.status == OBJ_ACTIVE) &&
           (gActors[t].obj.id == OBJ_ACTOR_ALLRANGE) && (gActors[t].health > 0);
}

// the closest of Fox and the team (Katt too) within range of p, -1: none
static s32 SFModBoss_IntruderNear(Vec3f* p, f32 range) {
    static const s8 sWho[] = { AI360_FOX, AI360_FALCO, AI360_SLIPPY, AI360_PEPPY, AI360_KATT };
    f32 best = SQ(range);
    s32 who = -1;
    s32 k;

    for (k = 0; k < ARRAY_COUNT(sWho); k++) {
        s32 t = sWho[k];
        Vec3f* q = (t == AI360_FOX) ? &gPlayer[0].pos : &gActors[t].obj.pos;
        f32 d;

        if (!SFModBoss_TargetFlies(t) || ((t != AI360_FOX) && (gActors[t].aiType != t))) {
            continue;
        }
        d = SQ(q->x - p->x) + SQ(q->y - p->y) + SQ(q->z - p->z);
        if (d < best) {
            best = d;
            who = t;
        }
    }
    return who;
}

// a tough fighter guarding Bolse's base: circles it, goes for whoever comes close, and doesn't follow anybody far
// from it
static void SFModBoss_GuardFighter(Actor* a) {
    s32 attacker = -1;
    Vec3f p;

    p.x = gBosses[0].obj.pos.x;
    p.y = gBosses[0].obj.pos.y + 800.0f;
    p.z = gBosses[0].obj.pos.z;
    if (a->iwork[20] == 0) {
        attacker = SFModBoss_IntruderNear(&p, 3500.0f);
    }
    if ((attacker >= 0) && SFModBoss_TargetFlies(attacker)) {
        a->aiIndex = attacker;
        a->state = SF360_STATE_CHASE;
        a->iwork[2] = AI360_FOX;
        a->iwork[20] = 150; // at it for 5 s at least
    }
    if (a->iwork[20] > 0) {
        a->iwork[20]--;
    }
    if (a->state == SF360_STATE_CHASE) {
        s32 t = a->aiIndex;

        if (SFModBoss_TargetFlies(t)) {
            Vec3f* q = (t == AI360_FOX) ? &gPlayer[0].pos : &gActors[t].obj.pos;

            if ((a->iwork[20] > 0) || ((SQ(q->x - p.x) + SQ(q->z - p.z)) < SQ(6000.0f))) {
                return;
            }
        }
    }
    // back to it, circling it (the roaming code keeps a destination while timer_0BC runs)
    {
        f32 angle = (((gGameFrameCount / 2) + (a - gActors) * 90) % 360) * M_DTOR;

        if (sBossDebug && ((gGameFrameCount % 60) == 0)) {
            printf("[SFBoss] guard %d at %.0f %.0f %.0f guards %.0f %.0f %.0f (dist %.0f)\n", (s32) (a - gActors),
                   a->obj.pos.x, a->obj.pos.y, a->obj.pos.z, p.x, p.y, p.z,
                   sqrtf(SQ(a->obj.pos.x - p.x) + SQ(a->obj.pos.z - p.z)));
            fflush(stdout);
        }

        a->state = SF360_STATE_ROAM;
        a->aiIndex = -1;
        a->iwork[20] = 0;
        a->fwork[1] = 50.0f; // speed and turning (the roaming code sets them only with a destination of its own)
        a->fwork[3] = 2.0f;
        a->fwork[4] = p.x + sinf(angle) * 1800.0f;
        a->fwork[5] = p.y + 300.0f;
        a->fwork[6] = p.z + cosf(angle) * 1800.0f;
        a->timer_0BC = 30;
    }
}

// turn a position around the center c (yaw: cos, sin)
static void SFModBoss_TurnAround(Vec3f* pos, Vec3f* c, f32 cs, f32 sn) {
    f32 x = pos->x - c->x;
    f32 z = pos->z - c->z;

    pos->x = c->x + x * cs + z * sn;
    pos->z = c->z - x * sn + z * cs;
}

float SFModBoss_SzAlongWay(void* actorPtr, float dx, float dz) {
    Actor* a = (Actor*) actorPtr;
    s32 slot = (s32) (a - gActors);
    f32 angle;

    if (!SFModBoss_On() || (slot < SF_SZ_MISSILE_FIRST) || (slot >= SF_SZ_MISSILE_FIRST + SF_SZ_MISSILES) ||
        (a->iwork[22] != SF_SIDE_DONE)) {
        return dz;
    }
    // turned back by its angle: its way in runs along z again
    angle = sSzMissileAngle[slot - SF_SZ_MISSILE_FIRST] * M_DTOR;
    return dx * sinf(angle) + dz * cosf(angle);
}

void SFModBoss_SzHitBy(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 slot = (s32) (a - gActors);

    sSzHitTurned = SFModBoss_On() && (slot >= SF_SZ_MISSILE_FIRST) &&
                   (slot < SF_SZ_MISSILE_FIRST + SF_SZ_MISSILES) && (a->iwork[22] == SF_SIDE_DONE);
    sSzHitAngle = sSzHitTurned ? sSzMissileAngle[slot - SF_SZ_MISSILE_FIRST] : 0.0f;
    if (sBossDebug) {
        printf("[SFBoss] frame %d: Sector Z: missile %d sets off the Great Fox's scene at %.0f from it\n",
               gGameFrameCount, slot,
               sqrtf(SQ(a->obj.pos.x - gBosses[0].obj.pos.x) + SQ(a->obj.pos.z - gBosses[0].obj.pos.z)));
        fflush(stdout);
    }
}

void SFModBoss_SzHitCamera(float* eyeX, float* eyeZ) {
    Vec3f eye;

    if (!sSzHitTurned) {
        return;
    }
    eye.x = *eyeX;
    eye.y = 0.0f;
    eye.z = *eyeZ;
    SFModBoss_TurnAround(&eye, &gBosses[0].obj.pos, cosf(sSzHitAngle * M_DTOR), sinf(sSzHitAngle * M_DTOR));
    *eyeX = eye.x;
    *eyeZ = eye.z;
}

// Star Wolf in Sector Z (Hard): their lines from Fortuna (during the first missile's scene, ROB's lines after it come
// later), gone when the mission is over
static void SFModBoss_SzStarWolf(void) {
    s32 i;

    if (sSzWolfTimer == 0) {
        return;
    }
    if ((gActors[0].state == 6) || (gPlayer[0].state == PLAYERSTATE_LEVEL_COMPLETE) ||
        (gPlayer[0].state == PLAYERSTATE_DOWN)) {
        for (i = AI360_WOLF; i <= AI360_ANDREW; i++) {
            if ((gActors[i].obj.status != OBJ_FREE) && (gActors[i].obj.id == OBJ_ACTOR_ALLRANGE) &&
                (gActors[i].aiType == i)) {
                Object_Kill(&gActors[i].obj, gActors[i].sfxSource);
            }
        }
        sSzWolfTimer = 0;
        return;
    }
    if (!sSzRobLater && (gActors[0].state == 2) && (gActors[0].timer_0BE == 550)) {
        // the first missile's scene just ended: ROB's three lines after Star Wolf's (still before the missile's
        // "Distance 50", 600 frames after the scene)
        gActors[0].timer_0BE += 150;
        sSzRobLater = true;
    }
    switch (sSzWolfTimer++) {
        case 20:
            if (gStarWolfTeamAlive[0] != 0) {
                Radio_PlayMessage(SFModGame_WolfIntroLine(0, gMsg_ID_9250), RCID_WOLF); // lines by encounter
            }
            break;
        case 120:
            if (gStarWolfTeamAlive[1] != 0) {
                Radio_PlayMessage(SFModGame_WolfIntroLine(1, gMsg_ID_9260), RCID_LEON);
            }
            break;
        case 220:
            if (gStarWolfTeamAlive[2] != 0) {
                Radio_PlayMessage(
                    SFModGame_WolfIntroLine(2, (gTeamShields[TEAM_ID_PEPPY] > 0) ? gMsg_ID_9275 : gMsg_ID_9270),
                    RCID_PIGMA);
            }
            break;
        case 340:
            if (gStarWolfTeamAlive[3] != 0) {
                Radio_PlayMessage(SFModGame_WolfIntroLine(3, gMsg_ID_9280), RCID_ANDREW);
            }
            break;
        default:
            return;
    }
    if (sBossDebug) {
        printf("[SFBoss] frame %d: Sector Z: Star Wolf line at %d, radio message %d (team shields %d %d %d)\n",
               gGameFrameCount, sSzWolfTimer - 1, gRadioMsgId, gTeamShields[TEAM_ID_FALCO],
               gTeamShields[TEAM_ID_SLIPPY], gTeamShields[TEAM_ID_PEPPY]);
        fflush(stdout);
    }
}

static void SFModBoss_SectorZUpdate(void) {
    Vec3f* gf = &gBosses[0].obj.pos; // the Great Fox (the missiles' target)
    s32 i;
    s32 k;

    for (i = SF_SZ_MISSILE_FIRST; i < SF_SZ_MISSILE_FIRST + SF_SZ_MISSILES; i++) {
        Actor* m = &gActors[i];
        Vec3f before;
        f32 angle;
        f32 cs;
        f32 sn;

        if ((m->obj.status == OBJ_FREE) || (m->obj.id != OBJ_ACTOR_ALLRANGE) || (m->aiType != AI360_MISSILE)) {
            continue;
        }
        if (m->iwork[22] == SF_SIDE_DONE) {
            s32 k2 = i - SF_SZ_MISSILE_FIRST;

            if ((m->iwork[9] > 300) && (m->dmgType == DMG_NONE) &&
                ((SFModBoss_TestPhase() == 2) || ((SFModBoss_TestPhase() == 3) && (gAllRangeEventTimer < 3900)))) {
                // tests only: Fox shoots the missile down after 10 s (3: only the first wave's)
                m->dmgType = DMG_BEAM;
                m->damage = 1000;
                m->dmgSource = AI360_FOX + 1;
            }

            if ((s32) m->iwork[9] < sSzMissileTime[k2]) {
                // the first wave's scene is over: the level puts its missile back (x 0, z 35000), turned again
                angle = sSzMissileAngle[k2];
                m->obj.pos.x = 0.0f;
                SFModBoss_TurnAround(&m->obj.pos, gf, cosf(angle * M_DTOR), sinf(angle * M_DTOR));
                if (sBossDebug) {
                    printf("[SFBoss] frame %d: Sector Z: missile %d back at %.0f %.0f %.0f\n", gGameFrameCount, i,
                           m->obj.pos.x, m->obj.pos.y, m->obj.pos.z);
                    fflush(stdout);
                }
            }
            sSzMissileTime[k2] = (s32) m->iwork[9];
            continue;
        }
        // a new missile: from a random side (chosen at the start, the radar warned of it), the same distance away
        m->iwork[22] = SF_SIDE_DONE;
        sSzMissileTime[i - SF_SZ_MISSILE_FIRST] = (s32) m->iwork[9];
        before = m->obj.pos;
        SFModBoss_SzPlan();
        angle = sSzPlanned[SFModBoss_SzWave()][i - SF_SZ_MISSILE_FIRST];
        sSzMissileAngle[i - SF_SZ_MISSILE_FIRST] = angle;
        cs = cosf(angle * M_DTOR);
        sn = sinf(angle * M_DTOR);
        SFModBoss_TurnAround(&m->obj.pos, gf, cs, sn);
        m->rot_0F4.y = m->obj.rot.y = fmodf(m->rot_0F4.y + angle, 360.0f);
        // the first wave's escorts fly with it (and its scene's camera looks at it)
        for (k = SF_SZ_MISSILE_FIRST + 3; k < SF_SZ_MISSILE_FIRST + 7; k++) {
            Actor* e = &gActors[k];

            if ((e->obj.status != OBJ_FREE) && (e->obj.id == OBJ_ACTOR_ALLRANGE) && (e->iwork[22] != SF_SIDE_DONE) &&
                (e->state == 5) && ((SQ(e->obj.pos.x - before.x) + SQ(e->obj.pos.z - before.z)) < SQ(1500.0f))) {
                e->iwork[22] = SF_SIDE_DONE;
                SFModBoss_TurnAround(&e->obj.pos, gf, cs, sn);
                e->rot_0F4.y = e->obj.rot.y = fmodf(e->rot_0F4.y + angle, 360.0f);
            }
        }
        if ((i == SF_SZ_MISSILE_FIRST) && (gActors[0].state == 10)) {
            SFModBoss_TurnAround(&gPlayer[0].cam.eye, gf, cs, sn);
            gPlayer[0].cam.at = m->obj.pos;
        }
        if (sBossDebug) {
            printf("[SFBoss] frame %d: Sector Z: missile %d from %.0f %.0f %.0f (turned %.0f), heading %.0f\n",
                   gGameFrameCount, i, m->obj.pos.x, m->obj.pos.y, m->obj.pos.z, angle, m->rot_0F4.y);
            fflush(stdout);
        }
        if ((i == SF_SZ_MISSILE_FIRST) && (gActors[0].state == 10) && SFModGame_Hard() && (sSzWolfTimer == 0)) {
            // Hard: Star Wolf comes with the first missile (all four, whoever was shot down before)
            for (k = 0; k < 4; k++) {
                gStarWolfTeamAlive[k] = true;
            }
            ActorAllRange_SpawnStarWolf();
            sSzWolfTimer = 1;
            sSzRobLater = false;
            SFModBoss_Log("Sector Z: Star Wolf comes");
        }
    }
    SFModBoss_SzStarWolf();
}

static void SFModBoss_BolseUpdate(void) {
    s32 state = gActors[0].state; // the event handler's
    Player* pl = &gPlayer[0];
    s32 i;

    if (state != sBoPrevState) {
        // the base falls (6) / its shield (10): the level's enemies go (10-29), the mod's with them
        if ((state == 6) || (state == 10)) {
            for (i = 30; i < ARRAY_COUNT(gActors); i++) {
                Actor* a = &gActors[i];
                bool twin = (a->obj.id == OBJ_ACTOR_ALLRANGE) && (a->iwork[22] == SF_TWIN_MARK);

                if (a->obj.status != OBJ_ACTIVE) {
                    continue;
                }
                if ((state == 6) && (twin || SFModBoss_IsFighter(a))) {
                    a->obj.status = OBJ_DYING;
                    a->timer_0BC = 30;
                } else if ((state == 10) && twin) {
                    Object_Kill(&a->obj, a->sfxSource);
                }
            }
        }
        sBoPrevState = state;
    }
    if (!SFModGame_Hard() || (state != 2) ||
        ((pl->state != PLAYERSTATE_ACTIVE) && (pl->state != PLAYERSTATE_U_TURN))) {
        return;
    }
    // Hard: every 2 minutes a tough fighter for the base
    if (++sBoGuardTimer >= 120 * 30) {
        f32 angle = SFModBoss_RandF() * 360.0f;
        Actor* f;

        sBoGuardTimer = 0;
        f = SFModBoss_SpawnFighter(SFFIGHTER_TOUGH, gBosses[0].obj.pos.x + sinf(angle * M_DTOR) * 9000.0f, 2000.0f,
                                   gBosses[0].obj.pos.z + cosf(angle * M_DTOR) * 9000.0f, angle + 180.0f, -1);
        if (f != NULL) {
            f->iwork[21] = SF_GUARD_CENTER;
            f->state = SF360_STATE_ROAM;
            f->aiIndex = -1;
            SFModBoss_Log("Bolse: a tough fighter guards the base");
        }
    }
}

static void SFModBoss_AllRangeDebug(void) {
    s32 twins = 0;
    s32 enemies = 0;
    s32 health = 0;
    s32 i;

    if (!sBossDebug || ((gGameFrameCount % 150) != 0)) {
        return;
    }
    for (i = AI360_ENEMY; i < ARRAY_COUNT(gActors); i++) {
        Actor* a = &gActors[i];

        if ((a->obj.status != OBJ_ACTIVE) || (a->obj.id != OBJ_ACTOR_ALLRANGE) || (a->aiType >= AI360_GREAT_FOX) ||
            SFModBoss_IsFighter(a)) {
            continue;
        }
        enemies++;
        twins += (a->iwork[22] == SF_TWIN_MARK);
        health = MAX(health, a->health);
    }
    printf("[SFBoss] %d: event state %d timer %d, enemies %d (twins %d, highest health %d), tough fighters %d, "
           "boss 1 state %d\n",
           gCurrentLevel, gActors[0].state, gAllRangeEventTimer, enemies, twins, health,
           SFModBoss_CountFighters(SFFIGHTER_TOUGH), gBosses[1].state);
    fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------
 * Andross (Venom 2)
 *  the head: picks its attacks at random (the original runs them in a fixed order and answers hits on its eyes
 *  with the electro attack), with half the pauses between them (its rest, the hovering before a hand attack, the
 *  chewing after it missed Fox); the electro attack also fires a normal shot at Fox every 2 s. Hard: the attacks
 *  themselves are 50% faster
 *  the brain: its two eyes (AI level 7, like all regular enemies) come back once it lost half its health (Hard:
 *  a third and two thirds of it); while they live it can't be hurt (as in the original). Hard: 4 more eyes chase
 *  Fox from the start (they don't come back), and once no eye is left the brain keeps dropping the brown blobs it
 *  otherwise only drops when its stem is hit
 *  the escape: monkey statues swinging their arms (like Venom 1's, smaller to fit in) stand in the tunnel; James
 *  flies 10% (Hard 20%) faster
 * ------------------------------------------------------------------------------------------------ */

// fox_andross.c
extern void Andross_80189098(Boss* this);
extern void Andross_AndBrainWaste_Spawn(f32 xPos, f32 yPos, f32 zPos, f32 xVel, f32 yVel, f32 zVel);

#define SF_FREE_EYES 4
#define SF_ESC_STATUES 16
#define SF_ESC_STATUE_SCALE 0.58f // the statue (765 high, its arms reach 920) in the tunnel (554 high)
#define SF_SCENERY360 200         // (gScenery360 is allocated: 200 entries)

static f32 sAndrossExtra;           // extra animation frames owed
static s32 sAndrossShotTimer;       // frames until the electro attack's next shot
static s32 sBrainRespawns;          // how often the brain's eyes came back
static bool sBrainFightOn;          // the brain's fight runs (its eyes were released)
static s32 sFreeEyes[SF_FREE_EYES] = { -1, -1, -1, -1 }; // actor slots of the free eyes (-1: none)
static s32 sEscStatues;             // statues that got their own hitbox
static f32 sEscStatueHitbox[SF_ESC_STATUES][32];
static s32 sEscStatueSlot[SF_ESC_STATUES]; // actor slots of the statues placed (tests)
static s32 sEscStatuePlaced;
static f32 sEscTest[4]; // tests: the first statue's tunnel piece (x, z) and the way through it (x, z)

// the head's next attack, at random among those its hands allow
bool SFModBoss_AndrossNextAttack(void* bossPtr) {
    Boss* b = (Boss*) bossPtr;
    s32 pool[6];
    s32 n = 0;
    bool left = b->swork[4] >= 0;
    bool right = b->swork[5] >= 0;

    if (!SFModBoss_On()) {
        return false;
    }
    switch (b->state) {
        case 2:  // resting
        case 3:  // left hand: punch from above
        case 4:  // left hand: punch
        case 5:  // right hand: slap
        case 6:  // both hands
        case 12: // stunned (its eyes hit)
        case 13:
        case 14:
            break;
        default:
            return false; // after the electro attack, the spitting, the choking: it rests, as in the original
    }
    if (left) {
        pool[n++] = 3;
        pool[n++] = 4;
    }
    if (right) {
        pool[n++] = 5;
        pool[n++] = 7; // the electro attack (from the right hand)
    }
    if (left && right) {
        pool[n++] = 6;
    }
    pool[n++] = 17; // breathing in
    b->state = pool[SFModBoss_Rand() % n];
    switch (b->state) {
        case 5:
            b->timer_050 = 15; // hovering before the slap (30 in the original)
            break;
        case 6:
            b->timer_050 = 20; // before both hands (40)
            break;
        case 7:
            b->timer_050 = SFModGame_Hard() ? 100 : 150;
            break;
        case 17:
            b->timer_050 = SFModGame_Hard() ? 120 : 180;
            b->fwork[16] = 0.0f;
            break;
        default:
            break;
    }
    sAndrossExtra = 0.0f;
    sAndrossShotTimer = 0;
    if (sBossDebug) {
        printf("[SFBoss] frame %d: Andross attack %d (hands %d %d)\n", gGameFrameCount, b->state, b->swork[4],
               b->swork[5]);
        fflush(stdout);
    }
    return true;
}

// frames the head's states check exactly (sounds, a speed reset, catching Fox): extra frames never skip them
static bool SFModBoss_AndrossKeyFrame(s32 state, s32 frame) {
    switch (state) {
        case 3:
            return (frame == 60) || (frame == 76);
        case 4:
            return frame == 55;
        case 5:
            return frame == 5;
        case 6:
            return frame == 25;
        case 7:
            return frame == 48;
        case 15:
            return (frame == 15) || (frame == 20) || (frame == 45);
        case 16:
            return (frame == 10) || (frame == 13);
        case 17:
            return frame == 10;
        default:
            return false;
    }
}

// after the head's update: its pauses run twice as fast, Hard its attacks 50% faster; the electro attack's shots
void SFModBoss_AndrossTick(void* bossPtr, int32_t initialState) {
    Boss* b = (Boss*) bossPtr;
    f32 attack = SFModGame_Hard() ? 0.5f : 0.0f;
    f32 add = 0.0f;

    if (!SFModBoss_On()) {
        return;
    }
    if (b->state != initialState) {
        sAndrossExtra = 0.0f;
        sAndrossShotTimer = 0;
        return;
    }
    switch (b->state) {
        case 2: // resting
            add = 1.0f;
            break;
        case 3: // hovering until frame 60, then the punch
            add = (b->animFrame < 60) ? 1.0f : attack;
            break;
        case 4:
            add = (b->animFrame < 55) ? 1.0f : attack;
            break;
        case 5:
        case 6:
            add = (b->timer_050 == 0) ? attack : 0.0f; // (the hovering before them: their timers, halved)
            break;
        case 7:
            add = attack;
            if (b->animFrame > 48) { // the sparks
                if (sAndrossShotTimer <= 0) {
                    Effect_EnemyLaser(OBJ_EFFECT_ENEMY_LASER_1, b->vwork[10].x, b->vwork[10].y, b->vwork[10].z,
                                      gEnemyShotSpeed);
                    sAndrossShotTimer = SFModGame_Hard() ? 40 : 60;
                    SFModBoss_Log("Andross: electro shot");
                }
                sAndrossShotTimer--;
            }
            break;
        case 15: // chewing
        case 16: // spitting
            if (b->swork[8] == 0) { // ... with Fox missed
                add = 1.0f;
                if ((b->state == 16) && (b->timer_050 > 1)) {
                    b->timer_050--;
                }
            }
            break;
        case 17: // breathing in: Hard builds the pull up faster too
            add = attack;
            if (attack > 0.0f) {
                Math_SmoothStepToF(&b->fwork[16], 35.0f, 1.0f, 0.25f, 0.0f);
            }
            break;
        default:
            break;
    }
    sAndrossExtra += add;
    while (sAndrossExtra >= 1.0f) {
        if (SFModBoss_AndrossKeyFrame(b->state, b->animFrame) ||
            SFModBoss_AndrossKeyFrame(b->state, b->animFrame + 1)) {
            break;
        }
        b->animFrame++;
        sAndrossExtra -= 1.0f;
    }
    sAndrossExtra = MIN(sAndrossExtra, 2.0f);
}

static bool SFModBoss_EyeAlive(s32 slot) {
    return (slot >= 0) && (gActors[slot].obj.status == OBJ_ACTIVE) && (gActors[slot].obj.id == OBJ_ACTOR_ALLRANGE);
}

// the brain was hit (its health is already lowered): at its thresholds its two eyes come back
void SFModBoss_BrainHit(void* bossPtr) {
    Boss* b = (Boss*) bossPtr;
    s32 thresholds = SFModGame_Hard() ? 2 : 1;
    s32 next;

    if (!SFModBoss_On() || (sBrainRespawns >= thresholds) || (b->health <= 0)) {
        return;
    }
    // Medium: at half its health (200); Hard: after a third and after two thirds of it
    next = SFModGame_Hard() ? ((sBrainRespawns == 0) ? 134 : 68) : 100;
    if (b->health > next) {
        return;
    }
    sBrainRespawns++;
    Andross_80189098(b); // the eyes in gActors[10] and [11], held at the brain ...
    b->swork[5] = 60;    // ... for 2 s
    if (b->state == 3) {
        // it hunts Fox only without eyes
        b->state = 1;
        b->timer_050 = 50;
        b->fwork[1] = 50.0f;
    }
    AUDIO_PLAY_SFX(NA_SE_VO_ANDROSS_LAUGH, b->sfxSource, 4);
    if (sBossDebug) {
        printf("[SFBoss] frame %d: Andross brain: eyes back (%d), health %d\n", gGameFrameCount, sBrainRespawns,
               b->health);
        fflush(stdout);
    }
}

static void SFModBoss_SpawnFreeEyes(Boss* brain) {
    s32 n = 0;
    s32 i;

    for (i = 12; (i < ARRAY_COUNT(gActors)) && (n < SF_FREE_EYES); i++) {
        Actor* a = &gActors[i];
        f32 angle = (n * 90.0f + 45.0f) * M_DTOR;

        if (a->obj.status != OBJ_FREE) {
            continue;
        }
        // like the brain's own eyes (Andross_80189098), around it
        Actor_Initialize(a);
        a->obj.status = OBJ_INIT;
        a->obj.id = OBJ_ACTOR_ALLRANGE;
        a->aiType = AI360_ENEMY;
        a->aiIndex = AI360_FOX;
        a->health = 200;
        a->obj.pos.x = brain->obj.pos.x + sinf(angle) * 1500.0f;
        a->obj.pos.y = brain->obj.pos.y;
        a->obj.pos.z = brain->obj.pos.z + cosf(angle) * 1500.0f;
        a->obj.rot.y = angle / M_DTOR;
        Object_SetInfo(&a->info, a->obj.id);
        a->info.hitbox = SEGMENTED_TO_VIRTUAL(gCubeHitbox150);
        sFreeEyes[n++] = i;
    }
    SFModBoss_Log("Andross brain: the free eyes come");
}

static void SFModBoss_KillFreeEyes(void) {
    s32 n;

    for (n = 0; n < SF_FREE_EYES; n++) {
        if (SFModBoss_EyeAlive(sFreeEyes[n])) {
            Object_Kill(&gActors[sFreeEyes[n]].obj, gActors[sFreeEyes[n]].sfxSource);
        }
        sFreeEyes[n] = -1;
    }
}

float SFModBoss_JamesFaster(float value) {
    return SFModBoss_On() ? value * SFModBoss_Pick(1.0f, 1.1f, 1.2f) : value;
}

// the escape's layout is loaded: a statue in every second piece of tunnel on James's route (from the third on)
void SFModBoss_AndrossEscapeSetup(void) {
    s32 seg[64];
    s32 segMark[64];
    s32 n = 0;
    s32 i;
    s32 j;
    s32 k;

    sEscStatues = 0;
    sEscStatuePlaced = 0;
    if (!SFModBoss_On() || (gScenery360 == NULL)) {
        return;
    }
    for (i = 0; i < SF_SCENERY360; i++) {
        Scenery360* w = &gScenery360[i];
        f32 c;
        f32 sn;
        s32 first = 1000;

        if ((w->obj.status != OBJ_ACTIVE) || (w->obj.id != OBJ_SCENERY_AND_PATH_WALLS)) {
            continue;
        }
        c = cosf(w->obj.rot.y * M_DTOR);
        sn = sinf(w->obj.rot.y * M_DTOR);
        // a marker of James's route inside the piece (the tunnel runs along its z: 2194 long, 680 wide)
        for (j = 0; j < SF_SCENERY360; j++) {
            Scenery360* m = &gScenery360[j];
            f32 dx;
            f32 dz;

            if ((m->obj.status != OBJ_ACTIVE) || (m->obj.id != OBJ_SCENERY_LEVEL_OBJECTS)) {
                continue;
            }
            dx = m->obj.pos.x - w->obj.pos.x;
            dz = m->obj.pos.z - w->obj.pos.z;
            if ((fabsf(dx * c - dz * sn) < 340.0f) && (fabsf(dx * sn + dz * c) < 1097.0f) && (m->pathIndex < first)) {
                first = m->pathIndex;
            }
        }
        if ((first < 1000) && (n < ARRAY_COUNT(seg))) {
            seg[n] = i;
            segMark[n] = first;
            n++;
        }
    }
    // in the route's order
    for (i = 1; i < n; i++) {
        for (j = i; (j > 0) && (segMark[j - 1] > segMark[j]); j--) {
            k = seg[j];
            seg[j] = seg[j - 1];
            seg[j - 1] = k;
            k = segMark[j];
            segMark[j] = segMark[j - 1];
            segMark[j - 1] = k;
        }
    }
    for (k = 2; (k < n) && (sEscStatuePlaced < SF_ESC_STATUES); k += 2) {
        Scenery360* w = &gScenery360[seg[k]];
        f32 side = (sEscStatuePlaced % 2) ? -1.0f : 1.0f;
        f32 lx = side * 265.0f; // its back to the wall
        f32 c = cosf(w->obj.rot.y * M_DTOR);
        f32 sn = sinf(w->obj.rot.y * M_DTOR);

        for (i = 1; i < ARRAY_COUNT(gActors); i++) {
            Actor* a = &gActors[i];

            if (a->obj.status != OBJ_FREE) {
                continue;
            }
            Actor_Initialize(a);
            a->obj.status = OBJ_INIT; // (Venom1_Ve1MonkeyStatue_Init lifts it by 488 and scales it)
            a->obj.id = OBJ_ACTOR_VE1_MONKEY_STATUE;
            a->obj.pos.x = w->obj.pos.x + lx * c;
            a->obj.pos.y = w->obj.pos.y - 277.0f; // on the floor
            a->obj.pos.z = w->obj.pos.z - lx * sn;
            a->obj.rot.y = fmodf(w->obj.rot.y - side * 90.0f + 360.0f, 360.0f); // facing across the tunnel
            a->animFrame = (sEscStatuePlaced * 23) % 76; // (77 frames)
            Object_SetInfo(&a->info, a->obj.id);
            Object_SetSfxSourceToPos(a->sfxSource, &a->obj.pos);
            if (sEscStatuePlaced == 0) {
                // tests: the way through the piece, from the one before it on the route
                Scenery360* prev = &gScenery360[seg[k - 1]];
                f32 ax = sn;
                f32 az = c;

                if (((w->obj.pos.x - prev->obj.pos.x) * ax + (w->obj.pos.z - prev->obj.pos.z) * az) < 0.0f) {
                    ax = -ax;
                    az = -az;
                }
                sEscTest[0] = w->obj.pos.x;
                sEscTest[1] = w->obj.pos.z;
                sEscTest[2] = ax;
                sEscTest[3] = az;
            }
            sEscStatueSlot[sEscStatuePlaced++] = i;
            if (sBossDebug) {
                printf("[SFBoss] Andross escape: statue %d (slot %d) in tunnel piece %d (marker %d) at %.0f %.0f %.0f "
                       "rot %.0f\n",
                       sEscStatuePlaced - 1, i, seg[k], segMark[k], a->obj.pos.x, a->obj.pos.y, a->obj.pos.z,
                       a->obj.rot.y);
            }
            break;
        }
    }
    if (sBossDebug) {
        printf("[SFBoss] Andross escape: %d tunnel pieces on the route, %d statues\n", n, sEscStatuePlaced);
        fflush(stdout);
    }
}

static void SFModBoss_EscapeStatueInit(Actor* a) {
    f32 s = SF_ESC_STATUE_SCALE;
    f32* original = (f32*) a->info.hitbox;

    // scaled around its origin, 488 above its feet: the feet stay on the floor
    a->fwork[20] = s;
    a->obj.pos.y += 488.0f * (s - 1.0f);
    if ((sEscStatues < SF_ESC_STATUES) && (original != NULL) &&
        SFModBoss_ScaleHitbox(original, sEscStatueHitbox[sEscStatues], ARRAY_COUNT(sEscStatueHitbox[0]), s)) {
        // its own (its update writes its arms' angles into the hitbox it uses)
        a->info.hitbox = sEscStatueHitbox[sEscStatues++];
    }
}

static s32 sAndrossTestStep;
static s32 sAndrossTestTimer;

// tests only: SFMOD_TEST_PHASE=2 the head dies when its fight starts, 3 also the brain once its eyes are out,
// 4 the brain goes through its thresholds (the eyes come back) first, 5 like 3, then Fox is put before the
// escape's first statue (slowly flying at it)
static void SFModBoss_AndrossTest(Boss* head, Boss* brain, bool brainOn) {
    s32 phase = SFModBoss_TestPhase();
    Player* pl = &gPlayer[0];

    if (phase < 2) {
        return;
    }
    if ((head->obj.status == OBJ_ACTIVE) && (head->obj.id == OBJ_BOSS_AND_ANDROSS) && (head->state >= 2) &&
        (head->state < 30) && (head->state != 9) && (head->state != 10)) {
        head->swork[4] = head->swork[5] = -1;
        head->health = 0;
        head->state = (gLevelPhase == 0) ? 30 : 32;
        head->fwork[9] = 0.0f;
        head->animFrame = 0;
        gCsFrameCount = 0;
        head->timer_05C = 100;
        sAndrossTestStep = 0;
        SFModBoss_Log("test: the head dies");
    }
    if ((phase == 6) && brainOn && (brain->state == 21) && (pl->state == PLAYERSTATE_ACTIVE) &&
        (sEscStatuePlaced > 0) && (sAndrossTestStep != 100)) {
        // the first statue 1500 ahead of Fox, facing him (to see it from the front)
        Actor* st = &gActors[sEscStatueSlot[0]];
        f32 yaw = (pl->yRot_114 + 180.0f) * M_DTOR;

        st->obj.pos.x = pl->pos.x + sinf(yaw) * 1500.0f + cosf(yaw) * 220.0f; // a bit to the side
        st->obj.pos.z = pl->pos.z + cosf(yaw) * 1500.0f - sinf(yaw) * 220.0f;
        st->obj.rot.y = pl->yRot_114;
        pl->baseSpeed = (getenv("SFMOD_TEST_SPEED") != NULL) ? atof(getenv("SFMOD_TEST_SPEED")) : 10.0f;
        sAndrossTestStep = 100;
        SFModBoss_Log("test: Fox before the first statue");
    }
    if ((phase == 5) && brainOn && (brain->state == 21) && (sEscStatuePlaced > 0) &&
        (pl->state == PLAYERSTATE_ACTIVE) && (sAndrossTestStep != 100)) {
        // the escape: Fox 1500 before the first statue's piece of tunnel, slowly flying at it
        f32 back = (getenv("SFMOD_TEST_BACK") != NULL) ? atof(getenv("SFMOD_TEST_BACK")) : 1500.0f;

        pl->pos.x = sEscTest[0] - sEscTest[2] * back;
        pl->pos.z = pl->trueZpos = sEscTest[1] - sEscTest[3] * back;
        pl->pos.y = 300.0f;
        pl->yRot_114 = fmodf(Math_RadToDeg(Math_Atan2F(sEscTest[2], sEscTest[3])) + 180.0f, 360.0f);
        pl->rot.y = 0.0f;
        pl->baseSpeed = (getenv("SFMOD_TEST_SPEED") != NULL) ? atof(getenv("SFMOD_TEST_SPEED")) : 10.0f;
        sAndrossTestStep = 100;
        SFModBoss_Log("test: Fox before the first statue");
    }
    if ((phase >= 5) && (sAndrossTestStep == 100) && (getenv("SFMOD_TEST_HOLD") != NULL)) {
        pl->pos.y = 300.0f; // tests: Fox stays in the middle of the tunnel
        pl->rot.x = 0.0f;
    }
    if ((phase >= 5) && (sAndrossTestStep == 100) && ((gGameFrameCount % 5) == 0)) {
        Actor* st = &gActors[sEscStatueSlot[0]];

        printf("[SFBoss] test: Fox %.0f %.0f %.0f yRot %.0f speed %.1f, statue %d at %.0f %.0f %.0f anim %d arms %.0f "
               "%.0f, hit %d\n",
               pl->pos.x, pl->pos.y, pl->pos.z, pl->yRot_114, pl->baseSpeed, st->obj.id, st->obj.pos.x, st->obj.pos.y,
               st->obj.pos.z, st->animFrame, st->info.hitbox[8], st->info.hitbox[18], pl->hitTimer);
        fflush(stdout);
    }
    if (!brainOn || !sBrainFightOn || (brain->state >= 20) || (phase < 3)) {
        return;
    }
    if (++sAndrossTestTimer < 120) {
        return;
    }
    switch (sAndrossTestStep) {
        case 0: // all eyes gone
            if (SFModBoss_EyeAlive(10)) {
                Object_Kill(&gActors[10].obj, gActors[10].sfxSource);
            }
            if (SFModBoss_EyeAlive(11)) {
                Object_Kill(&gActors[11].obj, gActors[11].sfxSource);
            }
            SFModBoss_KillFreeEyes();
            sAndrossTestStep = 1;
            break;
        case 1: // a hit (handled by the brain's own code)
            if ((phase == 4) && (sBrainRespawns < (SFModGame_Hard() ? 2 : 1))) {
                brain->health = (SFModGame_Hard() ? ((sBrainRespawns == 0) ? 134 : 68) : 100) + 1;
            } else {
                brain->health = 1;
            }
            brain->dmgType = DMG_BEAM;
            brain->dmgPart = 1;
            brain->damage = 2;
            sAndrossTestStep = 0;
            sAndrossTestTimer = 0;
            break;
    }
}

static void SFModBoss_AndrossUpdate(void) {
    Boss* head = &gBosses[0];
    // (the head's death scene has it in gBosses[1], its fight and the escape in gBosses[0])
    Boss* brain = ((gBosses[1].obj.status == OBJ_ACTIVE) && (gBosses[1].obj.id == OBJ_BOSS_AND_BRAIN)) ? &gBosses[1]
                                                                                                   : &gBosses[0];
    Player* pl = &gPlayer[0];
    bool brainOn = (brain->obj.status == OBJ_ACTIVE) && (brain->obj.id == OBJ_BOSS_AND_BRAIN);
    bool eyes;
    s32 blobs = 0;
    s32 n;
    s32 i;

    SFModBoss_AndrossTest(head, brain, brainOn);
    if (!brainOn || (brain->state == 10)) {
        // before the brain's fight (also the head's): a new one
        if (sBrainFightOn) {
            SFModBoss_KillFreeEyes();
        }
        sBrainFightOn = false;
        if ((head->obj.status == OBJ_ACTIVE) && (head->obj.id == OBJ_BOSS_AND_ANDROSS)) {
            sBrainRespawns = 0;
        }
        if (brainOn) {
            sBrainRespawns = 0;
        }
        return;
    }
    if (brain->state >= 20) {
        // it dies: the free eyes go with it
        if (sBrainFightOn) {
            SFModBoss_KillFreeEyes();
            sBrainFightOn = false;
        }
        if (sBossDebug && (brain->state == 21) && (gActors[0].obj.id == OBJ_ACTOR_TEAM_ARWING) &&
            ((gGameFrameCount % 60) == 0)) {
            printf("[SFBoss] Andross escape: James speed %.1f (target %.1f, turn %.1f) marker %d\n", gActors[0].fwork[0],
                   gActors[0].fwork[1], gActors[0].fwork[2], gActors[0].counter_04E);
            fflush(stdout);
        }
        return;
    }
    if (!sBrainFightOn) {
        // the fight is on once the brain's eyes are released
        if ((brain->swork[5] != 0) || (pl->state != PLAYERSTATE_ACTIVE)) {
            return;
        }
        sBrainFightOn = true;
        for (n = 0; n < SF_FREE_EYES; n++) {
            sFreeEyes[n] = -1;
        }
        if (SFModGame_Hard()) {
            SFModBoss_SpawnFreeEyes(brain);
        }
        return;
    }
    eyes = SFModBoss_EyeAlive(10) || SFModBoss_EyeAlive(11);
    for (n = 0; n < SF_FREE_EYES; n++) {
        eyes = eyes || SFModBoss_EyeAlive(sFreeEyes[n]);
    }
    if (SFModGame_Hard() && !eyes && ((gGameFrameCount % 4) == 0)) {
        // only the brain is left: it keeps dropping its brown blobs
        for (i = 0; i < ARRAY_COUNT(gActors); i++) {
            blobs += (gActors[i].obj.status == OBJ_ACTIVE) && (gActors[i].obj.id == OBJ_ACTOR_AND_BRAIN_WASTE);
        }
        if (blobs < 40) {
            Andross_AndBrainWaste_Spawn(SFModBoss_RandCentered(100.0f) + brain->obj.pos.x,
                                        SFModBoss_RandCentered(300.0f) + (brain->obj.pos.y - 250.0f),
                                        SFModBoss_RandCentered(100.0f) + brain->obj.pos.z,
                                        SFModBoss_RandCentered(50.0f), SFModBoss_RandCentered(10.0f),
                                        SFModBoss_RandCentered(50.0f));
        }
    }
    if (sBossDebug && ((gGameFrameCount % 60) == 0)) {
        printf("[SFBoss] Andross brain: state %d health %d invulnerable %d, eyes %d %d free %d %d %d %d, respawns %d, "
               "blobs %d\n",
               brain->state, brain->health, brain->swork[4], SFModBoss_EyeAlive(10), SFModBoss_EyeAlive(11),
               SFModBoss_EyeAlive(sFreeEyes[0]), SFModBoss_EyeAlive(sFreeEyes[1]), SFModBoss_EyeAlive(sFreeEyes[2]),
               SFModBoss_EyeAlive(sFreeEyes[3]), sBrainRespawns, blobs);
        fflush(stdout);
    }
}

// fox_ti.c
extern s32* D_i5_801BBEF0;

static void SFModBoss_TitaniaUpdate(void) {
    Boss* b = &gBosses[0];

    if ((b->obj.status != OBJ_ACTIVE) || (b->obj.id != OBJ_BOSS_TI_GORAS) || (D_i5_801BBEF0 == NULL)) {
        return;
    }
    // tests only: SFMOD_TEST_PHASE=2 skips the first phase, 3 also makes every attack the spin attack
    if ((SFModBoss_TestPhase() >= 2) && (b->state == 3) && (D_i5_801BBEF0[27] > 0)) {
        D_i5_801BBEF0[27] = 0;
    }
    if ((SFModBoss_TestPhase() == 3) && (b->state >= 7) && (b->state <= 11) && (b->animFrame == 0) &&
        (b->swork[1] != 12)) {
        b->swork[1] = 12;
    }
    if (sBossDebug && ((gGameFrameCount % 30) == 0)) {
        printf("[SFBoss] Titania: state %d next %d frame %d parts %d %d %d %d regen %d/%d heart %d\n", b->state,
               b->swork[1], b->animFrame, b->swork[9], b->swork[10], b->swork[11], b->swork[12], b->swork[28],
               b->swork[27], b->swork[21]);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------------------------------------------
 * The team in boss fights with fighters around: it takes them on (and still keeps out of the boss fight)
 * ------------------------------------------------------------------------------------------------ */

bool SFModBoss_TeamFightsFighters(void* actorPtr) {
    Actor* t = (Actor*) actorPtr;
    Actor* best = NULL;
    f32 bestDist = 7000.0f;
    s32 i;

    if (!SFModBoss_On() || (gLevelMode != LEVELMODE_ALL_RANGE) || (t->health <= 0)) {
        return false;
    }
    for (i = AI360_ENEMY; i < SFFIGHTER_SLOTS; i++) {
        Actor* a = &gActors[i];
        f32 d;

        if ((a->obj.status != OBJ_ACTIVE) || (SFModBoss_FighterKind(a) == SFFIGHTER_NONE)) {
            continue;
        }
        d = sqrtf(SQ(a->obj.pos.x - t->obj.pos.x) + SQ(a->obj.pos.y - t->obj.pos.y) + SQ(a->obj.pos.z - t->obj.pos.z));
        if (a->aiIndex == t->index) {
            d *= 0.5f; // the one after it first
        }
        if (d < bestDist) {
            bestDist = d;
            best = a;
        }
    }
    if (best == NULL) {
        return false;
    }
    // fly at it, a bit ahead of it
    t->fwork[4] = best->obj.pos.x + best->vel.x * 10.0f;
    t->fwork[5] = best->obj.pos.y + best->vel.y * 10.0f;
    t->fwork[6] = best->obj.pos.z + best->vel.z * 10.0f;
    t->iwork[0] = 0;
    if ((bestDist < 2500.0f) && (((gGameFrameCount + t->index * 3) % 6) == 0)) {
        f32 dx = best->obj.pos.x - t->obj.pos.x;
        f32 dy = best->obj.pos.y - t->obj.pos.y;
        f32 dz = best->obj.pos.z - t->obj.pos.z;
        f32 len = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
        f32 fx = sinf(t->rot_0F4.y * M_DTOR);
        f32 fz = cosf(t->rot_0F4.y * M_DTOR);

        // in front of it (within about 25 degrees to the side)
        if ((len > 1.0f) && (((dx * fx + dz * fz) / len) > 0.9f)) {
            dx = dx / len * 100.0f;
            dy = dy / len * 100.0f;
            dz = dz / len * 100.0f;
            Actor_SpawnPlayerLaser(t->aiType, t->obj.pos.x + dx * 1.5f, t->obj.pos.y + dy * 1.5f,
                                   t->obj.pos.z + dz * 1.5f, dx, dy, dz, t->obj.rot.x, t->obj.rot.y, t->obj.rot.z);
        }
    }
    return true;
}

/* ------------------------------------------------------------------------------------------------
 * Actors with their own rules
 * ------------------------------------------------------------------------------------------------ */

void SFModBoss_NewPlaythrough(void) {
    sBossDebug = getenv("SFMOD_DEBUG_BOSS") != NULL;
    sRng = gSFRun.seed | 1;
    sGrangaFightersSent = false;
    sSyPhaseB = false;
    sSyRespawn[1] = sSyRespawn[2] = 0;
    sArcs[0] = sArcs[1] = sArcs[2] = -1;
    sBrainFightOn = false;
    sBrainRespawns = 0;
    sFreeEyes[0] = sFreeEyes[1] = sFreeEyes[2] = sFreeEyes[3] = -1;
}

void SFModBoss_OnNewActor(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;

    if ((a->obj.id == OBJ_ACTOR_ALLRANGE) && (a->aiType == AI360_EVENT_HANDLER)) {
        // an all-range mission starts (again)
        sBoGuardTimer = 0;
        sBoPrevState = -1;
        sSzWolfTimer = 0;
        sSzHitTurned = false;
    }
    if (!SFModBoss_On() || (a->obj.id != OBJ_ACTOR_ALLRANGE) ||
        ((gCurrentLevel != LEVEL_FORTUNA) && (gCurrentLevel != LEVEL_BOLSE))) {
        return;
    }
    // Fortuna, Bolse: the regular enemies have twice the health
    if ((a->aiType >= AI360_ENEMY) && (a->aiType < AI360_GREAT_FOX) && !SFModBoss_IsFighter(a) && (a->health > 0) &&
        (a->health < 1000)) {
        a->health *= 2;
    }
}

bool SFModBoss_ActorIsBossPart(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;

    // Macbeth's boss is an actor
    return (gCurrentLevel == LEVEL_MACBETH) && (a->obj.id == OBJ_ACTOR_207);
}

bool SFModBoss_ActorHasOwnFireRules(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;

    switch (a->obj.id) {
        case OBJ_ACTOR_MISSILE_SEEK_TEAM:
        case OBJ_ACTOR_MISSILE_SEEK_PLAYER:
            return true; // bosses' missiles
        case OBJ_ACTOR_207:
            return gCurrentLevel == LEVEL_MACBETH; // Macbeth's boss
        default:
            return false;
    }
}

void SFModBoss_Update(void) {
    if (!SFModBoss_On()) {
        return;
    }
    if (sBossDebug && ((gGameFrameCount % 120) == 0)) {
        printf("[SFBoss] frame %d: level %d mode %d path %.0f xPath %.0f load %d, player %d pos %.0f %.0f %.0f, boss0 "
               "%d id %d state %d health %d\n",
               gGameFrameCount, gCurrentLevel, gLevelMode, gPathProgress, gPlayer[0].xPath, gObjectLoadIndex,
               gPlayer[0].state, gPlayer[0].pos.x, gPlayer[0].pos.y, gPlayer[0].trueZpos, gBosses[0].obj.status,
               gBosses[0].obj.id, gBosses[0].state, gBosses[0].health);
        fflush(stdout);
    }
    switch (gCurrentLevel) {
        case LEVEL_CORNERIA:
            SFModBoss_CorneriaUpdate();
            SFModBoss_CarrierEnemies();
            break;
        case LEVEL_METEO:
            SFModBoss_MeteoUpdate();
            break;
        case LEVEL_SECTOR_Y:
            SFModBoss_SectorYUpdate();
            break;
        case LEVEL_SOLAR:
            SFModBoss_SolarUpdate();
            break;
        case LEVEL_MACBETH:
            SFModBoss_MacbethUpdate();
            break;
        case LEVEL_ZONESS:
            SFModBoss_ZonessUpdate();
            break;
        case LEVEL_AREA_6:
            SFModBoss_Area6Update();
            break;
        case LEVEL_TITANIA:
            SFModBoss_TitaniaUpdate();
            break;
        case LEVEL_VENOM_1:
            SFModBoss_Venom1Update();
            break;
        case LEVEL_VENOM_2:
            SFModBoss_Venom2Update();
            break;
        case LEVEL_VENOM_ANDROSS:
            SFModBoss_AndrossUpdate();
            break;
        case LEVEL_SECTOR_Z:
            SFModBoss_SectorZUpdate();
            SFModBoss_AllRangeDebug();
            break;
        case LEVEL_BOLSE:
            SFModBoss_BolseUpdate();
            SFModBoss_AllRangeDebug();
            break;
        case LEVEL_FORTUNA:
            if ((SFModBoss_TestPhase() == 2) && (gActors[0].state == 2) && (gAllRangeEventTimer > 300) &&
                (gAllRangeEventTimer < 6900)) {
                gAllRangeEventTimer = 6900; // tests only: the bomb soon
            }
            if (sBossDebug && (gShowAllRangeCountdown != 0) && ((gGameFrameCount % 150) == 0)) {
                printf("[SFBoss] Fortuna: event timer %d, countdown %d:%02d.%02d\n", gAllRangeEventTimer,
                       gAllRangeCountdown[0], gAllRangeCountdown[1], gAllRangeCountdown[2]);
                fflush(stdout);
            }
            SFModBoss_AllRangeDebug();
            break;
        case LEVEL_KATINA:
            SFModBoss_AllRangeDebug();
            break;
        default:
            break;
    }
    SFModBoss_UpdateFighters();
}

/* ------------------------------------------------------------------------------------------------
 * Tests only: start an on-rails level right before an object of its object list
 *   SFMOD_TEST_JUMP_OBJ=<object id>  SFMOD_TEST_JUMP_NTH=<n>  SFMOD_TEST_JUMP_BACK=<distance before it,
 *   default 1500>  SFMOD_TEST_JUMP_X=<path x>  SFMOD_TEST_DUMP_OBJECTS=1 lists the bosses
 * ------------------------------------------------------------------------------------------------ */

void SFModBoss_TestCheckpoint(void) {
    static s32 sDoneLevel = -1;
    const char* objEnv = getenv("SFMOD_TEST_JUMP_OBJ");
    const char* nthEnv = getenv("SFMOD_TEST_JUMP_NTH");
    const char* backEnv = getenv("SFMOD_TEST_JUMP_BACK");
    ObjectInit* list;
    s32 want;
    s32 nth;
    s32 found = 0;
    s32 i;

    if ((objEnv == NULL) && (getenv("SFMOD_TEST_DUMP_OBJECTS") == NULL)) {
        return;
    }
    if ((gLevelMode != LEVELMODE_ON_RAILS) || (sDoneLevel == gCurrentLevel) || (gCurrentLevel > LEVEL_VERSUS)) {
        return;
    }
    list = SEGMENTED_TO_VIRTUAL(gLevelObjectInits[gCurrentLevel]);
    if (list == NULL) {
        return;
    }
    want = (objEnv != NULL) ? atoi(objEnv) : -1;
    nth = (nthEnv != NULL) ? atoi(nthEnv) : 1;
    for (i = 0; (i < 10000) && (list[i].id > OBJ_INVALID); i++) {
        bool match = (list[i].id == want);

        if (getenv("SFMOD_TEST_DUMP_OBJECTS") &&
            (((list[i].id >= OBJ_BOSS_START) && (list[i].id < OBJ_ITEM_START)) ||
             (atoi(getenv("SFMOD_TEST_DUMP_OBJECTS")) == 2))) {
            printf("[SFBoss] level %d object %d: id %d z %.0f x %d y %d rot %d %d %d\n", gCurrentLevel, i, list[i].id,
                   list[i].zPos1, list[i].xPos, list[i].yPos, list[i].rot.x, list[i].rot.y, list[i].rot.z);
        }
        if (match && (objEnv != NULL) && (++found == nth)) {
            f32 back = (backEnv != NULL) ? atof(backEnv) : 1500.0f;

            sDoneLevel = gCurrentLevel;
            gSavedPathProgress = MAX(list[i].zPos1 - back, 0.0f);
            // the first object not behind the start (the loader stops at an object behind the path)
            gSavedObjectLoadIndex = 1;
            while ((gSavedObjectLoadIndex < i) && (list[gSavedObjectLoadIndex].zPos1 < gSavedPathProgress)) {
                gSavedObjectLoadIndex++;
            }
            if (getenv("SFMOD_TEST_JUMP_X") != NULL) {
                gPlayer[0].xPath = gPlayer[0].xPathTarget = atof(getenv("SFMOD_TEST_JUMP_X"));
                gPlayer[0].pos.x = gPlayer[0].xPath;
            }
            printf("[SFBoss] test: level %d starts at object %d (id %d), path %.0f\n", gCurrentLevel,
                   gSavedObjectLoadIndex, list[i].id, gSavedPathProgress);
            break;
        }
    }
    fflush(stdout);
}
