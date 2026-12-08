#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "SFModGame.h"
#include "SFModBoss.h"
#include "SFModAI.h"
#include "SFModScript.h"
#include "SFMod.h"
#include "global.h"
#include "assets/ast_radio.h"

/*
 * Main game: setup screen, playthrough state and the general rules of the difficulties.
 *
 * Easy is the original game. Medium and Hard (the rules of the single bosses and missions are in SFModBoss.c):
 *  - bosses have +50% / +100% health (they take 1/1.5 or 1/2 of the damage)
 *  - Star Wolf flies with AI level 4 / 7 and has the shields Fox has without gold rings (255 instead of 100);
 *    the team flies on the same level as Star Wolf (and takes less damage, like better pilots)
 *  - regular enemies in the dogfights fly with AI level 7
 *  - enemies that shoot in the original shoot twice as fast: every shot comes once more after half the time
 *    since the enemy's previous shot. Hard: every bullet gets a second one, fanned out a little
 *  - enemies that never shoot in the original shoot at Fox (Hard: twice as often, with two bullets)
 *  - Hard: Star Wolf appears in every mission it can appear in (Bolse even after it was beaten in Fortuna)
 *  - Medium/Hard: Venom via Area 6 is Venom 1 with its boss, then Star Wolf, then the real Andross
 * The player's own damage and wings are never touched.
 *
 * Every named pilot gets a personality for the whole playthrough (the same ones the VS CPUs use),
 * and allies and Star Wolf pick up and use power-ups in dogfights.
 */

// fox_option.c
extern void Option_SFMod_ReturnToMainMenu(void);
extern void Option_SFMod_StartMainGame(void);
extern void Option_SFMod_StartLevel(s32 level);
// fox_effect.c
extern void func_effect_8007E6B8(Effect* this, u32 objId, f32 xPos, f32 yPos, f32 zPos, f32 speed);
extern void func_effect_80083D2C(f32 xPos, f32 yPos, f32 zPos, f32 srcZ);
// fox_enmy2.c
extern void ActorEvent_SpawnEffect374(f32 xPos, f32 yPos, f32 zPos);

SFRunState gSFRun;
static bool sStoryAIDebug = false;
static bool sFireDebug = false;

static const char* sDifficultyNames[3] = { "EASY", "MEDIUM", "HARD" };

static const char* sModeNames[SFGAME_MODE_COUNT] = { "STORY", "GAUNTLET", "MISSION PRACTICE" };

#define CVAR_SFGAME_PREFIX "gSFMod.Game."

static u32 sRng = 0x2545F491;

static u32 SFModGame_Rand(void) {
    sRng ^= sRng << 13;
    sRng ^= sRng >> 17;
    sRng ^= sRng << 5;
    return sRng;
}

static f32 SFModGame_RandF(void) {
    return (SFModGame_Rand() & 0xFFFFFF) / (f32) 0x1000000;
}

// stochastic rounding keeps the average exact
static s32 SFModGame_RoundRandom(f32 v) {
    s32 base = (s32) v;

    return base + ((SFModGame_RandF() < (v - base)) ? 1 : 0);
}

int32_t SFModGame_Difficulty(void) {
    if (!gSFRun.active || gVersusMode || (gCurrentLevel == LEVEL_TRAINING)) {
        return SFDIFF_EASY;
    }
    return CLAMP(gSFRun.difficulty, SFDIFF_EASY, SFDIFF_HARD);
}

bool SFModGame_Medium(void) {
    return SFModGame_Difficulty() >= SFDIFF_MEDIUM;
}

bool SFModGame_Hard(void) {
    return SFModGame_Difficulty() >= SFDIFF_HARD;
}

const char* SFModGame_DifficultyName(int32_t level) {
    return sDifficultyNames[CLAMP(level, SFDIFF_EASY, SFDIFF_HARD) - 1];
}

static u32 sSeedOverride = 0; // tests only

static void SFModGame_NewPlaythrough(void) {
    s32 i;

    gSFRun.seed = (sSeedOverride != 0) ? sSeedOverride : ((u32) osGetTime() ^ 0x9E3779B9u);
    sRng = gSFRun.seed | 1;
    for (i = 0; i < SFRUN_CHARACTER_COUNT; i++) {
        gSFRun.personality[i] = SFModGame_Rand() % SFAI_PersonalityCount();
    }
    gSFRun.redRoute = false;
    gSFRun.wolfMetLevels = 0;
    gSFRun.gauntletIndex = 0;
    gSFRun.gauntletCount = 0;
    if (gSFRun.mode == SFGAME_GAUNTLET) {
        // Corneria first, Venom last, the rest shuffled. Easy: Venom 2 as in the original (Star Wolf, then
        // Andross); Medium and Hard: the long way (Venom 1, Star Wolf, the real Andross)
        static const s32 sMiddle[] = {
            LEVEL_METEO,   LEVEL_FORTUNA, LEVEL_KATINA,  LEVEL_AQUAS,    LEVEL_SECTOR_X, LEVEL_SOLAR, LEVEL_SECTOR_Y,
            LEVEL_ZONESS,  LEVEL_TITANIA, LEVEL_MACBETH, LEVEL_SECTOR_Z, LEVEL_BOLSE,    LEVEL_AREA_6,
        };
        s32 order[ARRAY_COUNT(sMiddle)];
        s32 n;

        memcpy(order, sMiddle, sizeof(order));
        for (n = ARRAY_COUNT(order) - 1; n > 0; n--) {
            s32 j = SFModGame_Rand() % (n + 1);
            s32 t = order[n];

            order[n] = order[j];
            order[j] = t;
        }
        gSFRun.gauntlet[gSFRun.gauntletCount++] = LEVEL_CORNERIA;
        for (n = 0; n < ARRAY_COUNT(order); n++) {
            gSFRun.gauntlet[gSFRun.gauntletCount++] = order[n];
        }
        gSFRun.gauntlet[gSFRun.gauntletCount++] =
            (gSFRun.difficulty >= SFDIFF_MEDIUM) ? LEVEL_VENOM_1 : LEVEL_VENOM_2;
        printf("[SFGame] gauntlet:");
        for (n = 0; n < gSFRun.gauntletCount; n++) {
            printf(" %d", gSFRun.gauntlet[n]);
        }
        printf("\n");
    }
    gSFRun.active = true;
    sStoryAIDebug = getenv("SFMOD_DEBUG_STORYAI") != NULL;
    sFireDebug = getenv("SFMOD_DEBUG_FIRE") != NULL;
    SFModBoss_NewPlaythrough();
    printf("[SFGame] new %s, difficulty %s, expert %d\n", sModeNames[gSFRun.mode],
           SFModGame_DifficultyName(gSFRun.difficulty), gSFRun.expert);
    fflush(stdout);
}

static s32 sEndedMode = -1; // mode of the playthrough that ended when the menu was entered (-1: none)
static void SFModGame_GauntletResult(const char* what);
static bool sReturnToSetup = false;

static void SFModGame_MenuAudioSetup(void);

void SFModGame_OnMenuEntered(void) {
    SFModGame_MenuAudioSetup();
    // back in the main menu: the playthrough is over
    sEndedMode = gSFRun.active ? gSFRun.mode : -1;
    if (gSFRun.active && (gSFRun.mode == SFGAME_GAUNTLET) && (gLastGameState == GSTATE_ENDING)) {
        // the whole gauntlet is done: back to the setup screen with the result
        gSFRun.gauntletIndex = gSFRun.gauntletCount - 1;
        SFModGame_GauntletResult("GAUNTLET COMPLETE");
        sReturnToSetup = true;
    }
    gSFRun.active = false;
}

bool SFModGame_EndedRunIsRanked(void) {
    return (sEndedMode != SFGAME_GAUNTLET) && (sEndedMode != SFGAME_PRACTICE);
}

/* ------------------------------------------------------------------------------------------------
 * Personalities of the named pilots (all-range actors use their AI360 index as actor slot)
 * ------------------------------------------------------------------------------------------------ */

static s32 SFModGame_RunCharacter(s32 aiType) {
    switch (aiType) {
        case AI360_FALCO:
            return SFRUN_FALCO;
        case AI360_SLIPPY:
            return SFRUN_SLIPPY;
        case AI360_PEPPY:
            return SFRUN_PEPPY;
        case AI360_WOLF:
            return SFRUN_WOLF;
        case AI360_LEON:
            return SFRUN_LEON;
        case AI360_PIGMA:
            return SFRUN_PIGMA;
        case AI360_ANDREW:
            return SFRUN_ANDREW;
        case AI360_BILL:
            return SFRUN_BILL;
        case AI360_KATT:
            return SFRUN_KATT;
        default:
            return -1;
    }
}

static const SFAIPersonality* SFModGame_PersonalityOf(s32 aiType) {
    s32 c = SFModGame_RunCharacter(aiType);

    if (!gSFRun.active || (c < 0)) {
        return NULL;
    }
    return SFAI_GetPersonality(gSFRun.personality[c]);
}

static bool SFModGame_IsStarWolf(s32 aiType) {
    return (aiType >= AI360_WOLF) && (aiType <= AI360_ANDREW);
}

static bool SFModGame_IsAlly(s32 aiType) {
    return ((aiType >= AI360_FALCO) && (aiType <= AI360_PEPPY)) || (aiType == AI360_KATT) || (aiType == AI360_BILL);
}

// Easy: the original AI. Medium: Star Wolf and the team on level 4, Hard on 7; the other dogfighters on 7
// (tough fighters of the missions, SFModBoss.c, count as Star Wolf).
int32_t SFModGame_AILevel(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 d = SFModGame_Difficulty();

    if (d <= SFDIFF_EASY) {
        return 1;
    }
    if (SFModGame_IsStarWolf(a->aiType) || SFModGame_IsAlly(a->aiType) || SFModBoss_IsToughFighter(a)) {
        return (d >= SFDIFF_HARD) ? 7 : 4;
    }
    return 7;
}

/* ------------------------------------------------------------------------------------------------
 * Bosses: +50% (Medium) / +100% (Hard) health. Star Wolf: the shields of Fox with three gold rings.
 * ------------------------------------------------------------------------------------------------ */

uint16_t SFModGame_ScaleBossDamage(uint16_t damage) {
    f32 factor;

    switch (SFModGame_Difficulty()) {
        case SFDIFF_MEDIUM:
            factor = 1.0f / 1.5f;
            break;
        case SFDIFF_HARD:
            factor = 0.5f;
            break;
        default:
            return damage;
    }
    if (damage == 31) {
        // Aquas checks this exact value for charged shots: let some of them not count instead
        return (SFModGame_RandF() < factor) ? 31 : 0;
    }
    return (u16) SFModGame_RoundRandom(damage * factor);
}

uint16_t SFModGame_ScaleActorDamage(void* actorPtr, int32_t sourceId, uint16_t damage) {
    Actor* actor = (Actor*) actorPtr;

    // parts of bosses that are actors (SFModBoss.c knows them)
    if (SFModBoss_ActorIsBossPart(actor)) {
        return SFModGame_ScaleBossDamage(damage);
    }
    return damage;
}

int32_t SFModGame_StarWolfHealth(void) {
    // Medium/Hard: as many shields as Fox has without the three gold rings
    return SFModGame_Medium() ? 255 : 100;
}

int32_t SFModGame_StarWolfFleeHealth(void) {
    // in the original a pilot hit below 70 of 100 gives up his target
    return (SFModGame_StarWolfHealth() * 70) / 100;
}

float SFModGame_StarWolfShieldBar(int32_t health) {
    return health * 255.0f / SFModGame_StarWolfHealth();
}

bool SFModGame_StarWolfAlways(void) {
    return SFModGame_Hard();
}

/* ------------------------------------------------------------------------------------------------
 * Enemy fire (Medium and Hard)
 *
 * Every shot an actor fires through the shot functions of fox_effect.c is reported here (Object_Update
 * tells which actor is updating). It comes once more after half the time since the actor's previous shot
 * (the first one after 20 frames), from where the actor is then: twice as fast. Hard: every bullet gets a
 * second one, turned a few degrees to the side. Bosses' own shots are left to SFModBoss.c.
 * Enemies that never shoot in the original (event actors whose script has no shooting action, and a list
 * of other enemies) fire aimed lasers at Fox while in front of him.
 * ------------------------------------------------------------------------------------------------ */

#define SFGAME_ACTORS ARRAY_COUNT(gActors)

static s32 sPrevStatus[SFGAME_ACTORS];
static u32 sSerial[SFGAME_ACTORS]; // which actor uses the slot (replays of a dead actor's shots are dropped)
static u32 sNextSerial = 1;
static bool sTwinLaser[SFGAME_ACTORS];
static s32 sBombs[SFGAME_ACTORS];
static s32 sMaxHealth[SFGAME_ACTORS];
static s32 sBombTimer[SFGAME_ACTORS];

typedef enum {
    SFSYNTH_NO,      // shoots in the original, or isn't an enemy that could shoot
    SFSYNTH_YES,     // an enemy that never shoots in the original
    SFSYNTH_PENDING, // event actor: decided once its script told what it is
} SFSynth;

static s32 sSynth[SFGAME_ACTORS];
static s32 sSynthTimer[SFGAME_ACTORS];
static u32 sScriptActions[SFGAME_ACTORS];
static u32 sScriptSerial[SFGAME_ACTORS]; // sScriptActions belongs to this actor
static s32 sLastShot[SFGAME_ACTORS];     // frame of the actor's last volley
static s32 sShotGap[SFGAME_ACTORS];      // frames between its last two volleys (0: unknown)
static s32 sFanSide[SFGAME_ACTORS];
static bool sFiredOwn[SFGAME_ACTORS];    // has fired on its own (a shooter of the original)

typedef enum {
    SFSHOOT_OWN,      // the actor's own update
    SFSHOOT_REPLAY,   // a shot fired once more by the mod
    SFSHOOT_NEW,      // a shot of an enemy that never shoots in the original
} SFShootContext;

static s32 sShotActor = -1;
static s32 sShotContext = SFSHOOT_OWN;

static void SFModGame_TrackActor(s32 i);

typedef enum {
    SFREPLAY_AIMED,
    SFREPLAY_AIMED_CAM,
    SFREPLAY_VEL,
    SFREPLAY_MTX,
    SFREPLAY_BALLS, // event action 4: blue energy balls
    SFREPLAY_RING,  // event action 19: ring of shots
} SFReplayKind;

typedef struct {
    u32 serial; // 0: free
    s16 actor;
    s16 kind;
    s32 objId;
    s32 timer;
    Vec3f offset; // where the shot came out, relative to the shooter
    Vec3f rot;
    Vec3f unk;
    Vec3f vel;
    Vec3f arg4;
    f32 speed;
    f32 scale2;
} SFShotReplay;

#define SF_REPLAYS 128
static SFShotReplay sReplays[SF_REPLAYS];
static s32 sFireStats[4]; // own shots, replays, new shooters' shots, extra bullets (debug)
static s32 sFireLost;      // extra bullets that found no free effect slot (debug)
static s32 sEffectsPeak;   // most effects at once (debug)

// fox_enmy2.c shooting actions of event scripts
#define SF_EVACT_SHOOTING                                                                                        \
    ((1u << EVACT_1) | (1u << EVACT_2) | (1u << EVACT_4) | (1u << EVACT_5) | (1u << EVACT_6) | (1u << EVACT_7) | \
     (1u << EVACT_8) | (1u << EVACT_16) | (1u << EVACT_17) | (1u << EVACT_19))

// enemies among the event actors (creatures, fighters, vehicles, turrets - no rocks, mines, walls, missiles)
static bool SFModGame_IsEnemyEvent(s32 eventType) {
    switch (eventType) {
        case EVID_VENOM_FIGHTER_1:
        case EVID_VENOM_FIGHTER_2:
        case EVID_VENOM_FIGHTER_3:
        case EVID_SPY_EYE:
        case EVID_GRANGA_FIGHTER_1:
        case EVID_GRANGA_FIGHTER_2:
        case EVID_FIREBIRD:
        case EVID_VENOM_TANK:
        case EVID_TRIPOD:
        case EVID_ATTACKER_1:
        case EVID_ATTACKER_2:
        case EVID_ATTACKER_3:
        case EVID_COMMANDER:
        case EVID_SPIDER:
        case EVID_SX_SPY_EYE:
        case EVID_SX_CANINE:
        case EVID_SX_WATCH_POST:
        case EVID_A6_HARLOCK_FRIGATE:
        case EVID_TI_BOMBER:
        case EVID_SX_BORZOI_FIGHTER:
        case EVID_ZO_PATROL_BOAT:
        case EVID_GAMMA_ON:
        case EVID_GAMMA_OFF:
        case EVID_ME_ROCK_GULL:
        case EVID_ME_FLIP_BOT:
        case EVID_ZO_BIRD:
        case EVID_AQ_OYSTER:
        case EVID_AQ_STARFISH:
        case EVID_SX_WARP_ENMY:
        case EVID_KILLER_BEE:
            return true;
        default:
            return false;
    }
}

// event actors that shoot in their own code (not through their script)
static bool SFModGame_EventShootsNatively(s32 eventType) {
    switch (eventType) {
        case EVID_CRUISER_GUN:
        case EVID_SY_LASER_TURRET:
        case EVID_MA_LASER_TURRET:
            return true;
        default:
            return false;
    }
}

// other enemies that never shoot in the original
static bool SFModGame_IsSilentEnemy(s32 objId) {
    switch (objId) {
        case OBJ_ACTOR_CO_GARUDA_1:
        case OBJ_ACTOR_CO_GARUDA_2:
        case OBJ_ACTOR_CO_GARUDA_3:
        case OBJ_ACTOR_CO_SKIBOT:
        case OBJ_ACTOR_TI_DESERT_CRAWLER:
        case OBJ_ACTOR_TI_RASCO:
        case OBJ_ACTOR_ZO_BIRD:
        case OBJ_ACTOR_ZO_DODORA:
        case OBJ_ACTOR_ZO_FISH:
        case OBJ_ACTOR_ZO_Z_GULL:
        case OBJ_ACTOR_ZO_SHRIMP:
        case OBJ_ACTOR_ZO_OBNEMA:
        case OBJ_ACTOR_AQ_ANGLERFISH:
        case OBJ_ACTOR_AQ_GAROA:
        case OBJ_ACTOR_AQ_SCULPIN:
        case OBJ_ACTOR_AQ_SPINDLYFISH:
        case OBJ_ACTOR_AQ_JELLYFISH:
            return true;
        default:
            return false;
    }
}

// does this actor's fire count as an enemy's (allies and dogfighters have their own rules, bosses' parts too)
static bool SFModGame_ShooterCounts(Actor* a) {
    if ((a->obj.id == OBJ_ACTOR_ALLRANGE) || (a->obj.id == OBJ_ACTOR_TEAM_BOSS) ||
        (a->obj.id == OBJ_ACTOR_TEAM_ARWING) || (a->obj.id == OBJ_ACTOR_CUTSCENE)) {
        return false;
    }
    return !SFModBoss_ActorHasOwnFireRules(a);
}

void SFModGame_SetShooter(int32_t actorIndex) {
    sShotActor = actorIndex;
    sShotContext = SFSHOOT_OWN;
}

// turn a shot's own velocity (the path velocity is added on top of it) by yaw (around the vertical) and pitch
void SFModGame_TurnShot(void* effectPtr, float yaw, float pitch) {
    Effect* d = (Effect*) effectPtr;
    f32 vx = d->vel.x - gPathVelX;
    f32 vy = d->vel.y - gPathVelY;
    f32 vz = d->vel.z + gPathVelZ;
    f32 c = cosf(yaw * M_DTOR);
    f32 s = sinf(yaw * M_DTOR);
    f32 len = sqrtf(SQ(vx) + SQ(vy) + SQ(vz));
    f32 nx = vx * c + vz * s;
    f32 nz = -vx * s + vz * c;

    vy += len * sinf(pitch * M_DTOR);
    d->vel.x = nx + gPathVelX;
    d->vel.y = vy + gPathVelY;
    d->vel.z = nz - gPathVelZ;
    d->obj.rot.y += yaw;
    d->obj.rot.x -= pitch;
}

// Hard: a second bullet next to this one, turned yawOffset degrees around its own way up
void SFModGame_DoubleShot(void* effectPtr, float yawOffset) {
    Effect* e = (Effect*) effectPtr;
    s32 i;

    for (i = ARRAY_COUNT(gEffects) - 1; i >= 0; i--) {
        if (gEffects[i].obj.status == OBJ_FREE) {
            Effect* d = &gEffects[i];

            memcpy(d, e, sizeof(Effect));
            d->index = i;
            SFModGame_TurnShot(d, yawOffset, (SFModGame_RandF() - 0.5f) * 3.0f);
            sFireStats[3]++;
            return;
        }
    }
    sFireLost++;
}

// an aimed laser at Fox, turned yawOffset degrees (Star Wolf's bomb burst)
static void SFModGame_FannedLaser(f32 x, f32 y, f32 z, f32 yawOffset) {
    s32 i;

    for (i = ARRAY_COUNT(gEffects) - 1; i >= 0; i--) {
        if (gEffects[i].obj.status == OBJ_FREE) {
            Matrix_Push(&gCalcMatrix);
            func_effect_8007E6B8(&gEffects[i], OBJ_EFFECT_ENEMY_LASER_1, x, y, z, gEnemyShotSpeed);
            Matrix_Pop(&gCalcMatrix);
            if (yawOffset != 0.0f) {
                // the copy is turned, the original goes away again
                SFModGame_DoubleShot(&gEffects[i], yawOffset);
                Object_Kill(&gEffects[i].obj, gEffects[i].sfxSource);
            }
            break;
        }
    }
}

static f32 SFModGame_FanYaw(s32 i) {
    sFanSide[i] ^= 1;
    return (sFanSide[i] ? 1.0f : -1.0f) * (4.0f + SFModGame_RandF() * 2.0f);
}

// a shot of the actor sShotActor was just set up: the rest of the rules (true: replay it)
static SFShotReplay* SFModGame_ShotFired(void* effect) {
    s32 i = sShotActor;
    Actor* a;
    s32 gap;
    s32 n;

    if ((i < 0) || (i >= SFGAME_ACTORS) || !gSFRun.active || gVersusMode || !SFModGame_Medium()) {
        return NULL;
    }
    SFModGame_TrackActor(i);
    a = &gActors[i];
    if (!SFModGame_ShooterCounts(a)) {
        return NULL;
    }
    if (sShotContext == SFSHOOT_OWN) {
        sSynth[i] = SFSYNTH_NO; // it does shoot on its own
        sFiredOwn[i] = true;
        sFireStats[0]++;
    }
    if (SFModGame_Hard() && (effect != NULL)) {
        SFModGame_DoubleShot(effect, SFModGame_FanYaw(i));
    }
    if (sShotContext != SFSHOOT_OWN) {
        return NULL;
    }
    // twice as fast: the same shot once more, half the time since the actor's previous volley later
    if (sLastShot[i] != gGameFrameCount) {
        sShotGap[i] = (sLastShot[i] != 0) ? (gGameFrameCount - sLastShot[i]) : 0;
        sLastShot[i] = gGameFrameCount;
    }
    gap = sShotGap[i];
    if ((gap <= 0) || (gap > 160)) {
        gap = 40;
    }
    gap = CLAMP(gap, 6, 120);
    for (n = 0; n < SF_REPLAYS; n++) {
        if (sReplays[n].serial == 0) {
            SFShotReplay* r = &sReplays[n];

            memset(r, 0, sizeof(*r));
            r->serial = sSerial[i];
            r->actor = i;
            r->timer = gap / 2;
            return r;
        }
    }
    return NULL;
}

void SFModGame_OnShotAimed(void* effect, int32_t objId, float x, float y, float z, float speed, bool atCamera) {
    SFShotReplay* r = SFModGame_ShotFired(effect);

    if (r != NULL) {
        Actor* a = &gActors[r->actor];

        r->kind = atCamera ? SFREPLAY_AIMED_CAM : SFREPLAY_AIMED;
        r->objId = objId;
        r->offset.x = x - a->obj.pos.x;
        r->offset.y = y - a->obj.pos.y;
        r->offset.z = z - a->obj.pos.z;
        r->speed = speed;
    }
}

void SFModGame_OnShotVel(void* effect, int32_t objId, float x, float y, float z, float xRot, float yRot, float zRot,
                         float unkX, float unkY, float unkZ, float xVel, float yVel, float zVel, float scale2) {
    SFShotReplay* r = SFModGame_ShotFired(effect);

    if (r != NULL) {
        Actor* a = &gActors[r->actor];

        r->kind = SFREPLAY_VEL;
        r->objId = objId;
        r->offset.x = x - a->obj.pos.x;
        r->offset.y = y - a->obj.pos.y;
        r->offset.z = z - a->obj.pos.z;
        r->rot.x = xRot;
        r->rot.y = yRot;
        r->rot.z = zRot;
        r->unk.x = unkX;
        r->unk.y = unkY;
        r->unk.z = unkZ;
        r->vel.x = xVel;
        r->vel.y = yVel;
        r->vel.z = zVel;
        r->scale2 = scale2;
    }
}

void SFModGame_OnShotMtx(void* effect, int32_t objId, void* pos, void* rot, void* arg3, void* arg4, float scale2) {
    SFShotReplay* r = SFModGame_ShotFired(effect);

    if (r != NULL) {
        Actor* a = &gActors[r->actor];
        Vec3f* p = (Vec3f*) pos;

        r->kind = SFREPLAY_MTX;
        r->objId = objId;
        r->offset.x = p->x - a->obj.pos.x;
        r->offset.y = p->y - a->obj.pos.y;
        r->offset.z = p->z - a->obj.pos.z;
        r->rot = *(Vec3f*) rot;
        r->unk = *(Vec3f*) arg3;
        r->arg4 = *(Vec3f*) arg4;
        r->scale2 = scale2;
    }
}

// event action 4 (blue energy balls) or 19 (ring of shots), from where the actor is (extra: the second one, Hard)
static void SFModGame_EventShot(Actor* a, s32 kind, bool extra) {
    f32 x = extra ? 60.0f : 0.0f;

    if (kind == SFREPLAY_BALLS) {
        ActorEvent_SpawnEffect374(a->obj.pos.x + x, a->obj.pos.y - 20.0f, a->obj.pos.z);
    } else {
        func_effect_80083D2C(a->obj.pos.x + x, a->obj.pos.y + (extra ? 60.0f : 0.0f), a->obj.pos.z, 40.0f);
    }
    if (extra) {
        sFireStats[3]++;
    }
}

// ActorEvent_ProcessActions: the actor (sShotActor) just fired with action 4 or 19
void SFModGame_OnEventShotAction(void* actorPtr, int32_t action) {
    Actor* a = (Actor*) actorPtr;
    s32 kind = (action == EVACT_4) ? SFREPLAY_BALLS : SFREPLAY_RING;
    SFShotReplay* r = SFModGame_ShotFired(NULL);

    if (r != NULL) {
        r->kind = kind;
    }
    if (SFModGame_Hard() && SFModGame_ShooterCounts(a)) {
        SFModGame_EventShot(a, kind, true);
    }
}

void SFModGame_OnEventScript(void* actorPtr, const char* scriptTable) {
    Actor* a = (Actor*) actorPtr;
    s32 i = a->index;

    if ((i < 0) || (i >= SFGAME_ACTORS) || !gSFRun.active) {
        return;
    }
    SFModGame_TrackActor(i);
    if (sScriptSerial[i] == sSerial[i]) {
        return;
    }
    sScriptSerial[i] = sSerial[i];
    sScriptActions[i] = SFModScript_Actions(scriptTable, a->aiType);
}

static void SFModGame_FireReplays(void) {
    s32 n;

    for (n = 0; n < SF_REPLAYS; n++) {
        SFShotReplay* r = &sReplays[n];
        Actor* a;
        Vec3f p;

        if (r->serial == 0) {
            continue;
        }
        if (--r->timer > 0) {
            continue;
        }
        a = &gActors[r->actor];
        if ((a->obj.status != OBJ_ACTIVE) || (sSerial[r->actor] != r->serial) ||
            (gPlayer[0].state != PLAYERSTATE_ACTIVE)) {
            r->serial = 0;
            continue;
        }
        p.x = a->obj.pos.x + r->offset.x;
        p.y = a->obj.pos.y + r->offset.y;
        p.z = a->obj.pos.z + r->offset.z;
        sShotActor = r->actor;
        sShotContext = SFSHOOT_REPLAY;
        switch (r->kind) {
            case SFREPLAY_AIMED:
                Effect_EnemyLaser(r->objId, p.x, p.y, p.z, r->speed);
                break;
            case SFREPLAY_AIMED_CAM:
                func_effect_8007F20C(r->objId, p.x, p.y, p.z, r->speed);
                break;
            case SFREPLAY_VEL:
                func_effect_8007F04C(r->objId, p.x, p.y, p.z, r->rot.x, r->rot.y, r->rot.z, r->unk.x, r->unk.y,
                                     r->unk.z, r->vel.x, r->vel.y, r->vel.z, r->scale2);
                break;
            case SFREPLAY_MTX:
                func_effect_8007EE68(r->objId, &p, &r->rot, &r->unk, &r->arg4, r->scale2);
                break;
            case SFREPLAY_BALLS:
            case SFREPLAY_RING:
                SFModGame_EventShot(a, r->kind, false);
                if (SFModGame_Hard()) {
                    SFModGame_EventShot(a, r->kind, true);
                }
                break;
        }
        sShotActor = -1;
        sShotContext = SFSHOOT_OWN;
        sFireStats[1]++;
        r->serial = 0;
    }
}

// an enemy that never shoots in the original: an aimed laser now and then while it is in front of Fox
static void SFModGame_UpdateNewShooter(s32 i) {
    Actor* a = &gActors[i];
    Player* pl = &gPlayer[0];
    f32 dx;
    f32 dy;
    f32 dz;

    if (sSynth[i] == SFSYNTH_PENDING) {
        // event actors: once the script made it something
        if ((a->eventType == EVID_FFF) || (sScriptSerial[i] != sSerial[i])) {
            return;
        }
        sSynth[i] = (!sFiredOwn[i] && SFModGame_IsEnemyEvent(a->eventType) &&
                     !SFModGame_EventShootsNatively(a->eventType) &&
                     !(sScriptActions[i] & SF_EVACT_SHOOTING) && !(sScriptActions[i] & (1u << 31)))
                        ? SFSYNTH_YES
                        : SFSYNTH_NO;
        if (sFireDebug) {
            printf("[SFFire] actor %d (event %d, script %d, actions %08X)%s\n", i, a->eventType, a->aiType,
                   sScriptActions[i], (sSynth[i] == SFSYNTH_YES) ? " shoots now" : "");
            fflush(stdout);
        }
    }
    if ((sSynth[i] != SFSYNTH_YES) || (a->health <= 0) || (pl->state != PLAYERSTATE_ACTIVE) ||
        SFModBoss_ActorHasOwnFireRules(a)) {
        return;
    }
    if (sSynthTimer[i] > 0) {
        sSynthTimer[i]--;
        return;
    }
    // Medium about every 2.5 s, Hard twice as often (and two bullets)
    sSynthTimer[i] = (s32) ((SFModGame_Hard() ? 40.0f : 80.0f) * (0.65f + SFModGame_RandF() * 0.7f));

    dx = a->obj.pos.x - pl->pos.x;
    dy = a->obj.pos.y - pl->pos.y;
    dz = a->obj.pos.z - pl->trueZpos;
    if (gLevelMode == LEVELMODE_ON_RAILS) {
        // only from in front of the player, inside the view
        if ((dz > -800.0f) || (dz < -7000.0f) || (fabsf(dx) > 3000.0f) || (fabsf(dy) > 2500.0f)) {
            return;
        }
    } else if ((SQ(dx) + SQ(dy) + SQ(dz)) > SQ(4500.0f)) {
        return;
    }
    sShotActor = i;
    sShotContext = SFSHOOT_NEW;
    sFireStats[2]++;
    Effect_EnemyLaser(OBJ_EFFECT_ENEMY_LASER_1, a->obj.pos.x, a->obj.pos.y, a->obj.pos.z, gEnemyShotSpeed);
    sShotActor = -1;
    sShotContext = SFSHOOT_OWN;
}

static void SFModGame_NewActor(s32 i) {
    Actor* a = &gActors[i];

    sSerial[i] = sNextSerial++;
    if (sNextSerial == 0) {
        sNextSerial = 1;
    }
    sTwinLaser[i] = false;
    sBombs[i] = 0;
    sBombTimer[i] = 0;
    SFModBoss_OnNewActor(a); // (it may change its health)
    sMaxHealth[i] = a->health;
    sLastShot[i] = 0;
    sShotGap[i] = 0;
    sFiredOwn[i] = false;
    sSynthTimer[i] = 30 + (s32) (SFModGame_RandF() * 60.0f);
    if (a->obj.id == OBJ_ACTOR_EVENT) {
        sSynth[i] = SFSYNTH_PENDING;
    } else {
        sSynth[i] = SFModGame_IsSilentEnemy(a->obj.id) ? SFSYNTH_YES : SFSYNTH_NO;
    }
}

// a new actor in the slot? (called every frame and when a shot or script of the actor is reported)
static void SFModGame_TrackActor(s32 i) {
    if (gActors[i].obj.status != OBJ_ACTIVE) {
        sPrevStatus[i] = gActors[i].obj.status;
    } else if (sPrevStatus[i] != OBJ_ACTIVE) {
        sPrevStatus[i] = OBJ_ACTIVE;
        SFModGame_NewActor(i);
    }
}

static s32 SFModGame_TeamShieldIndex(s32 aiType) {
    switch (aiType) {
        case AI360_FALCO:
            return TEAM_ID_FALCO;
        case AI360_SLIPPY:
            return TEAM_ID_SLIPPY;
        case AI360_PEPPY:
            return TEAM_ID_PEPPY;
        case AI360_KATT:
            return TEAM_ID_KATT;
        case AI360_BILL:
            return TEAM_ID_BILL;
        default:
            return -1;
    }
}

// Allies and Star Wolf fly through power-ups and use them
static void SFModGame_UpdatePowerUps(s32 i) {
    Actor* a = &gActors[i];
    s32 n;

    if ((a->obj.id != OBJ_ACTOR_ALLRANGE) || !(SFModGame_IsAlly(a->aiType) || SFModGame_IsStarWolf(a->aiType)) ||
        (a->health <= 0)) {
        return;
    }

    for (n = 0; n < ARRAY_COUNT(gItems); n++) {
        Item* item = &gItems[n];
        f32 dist2;
        bool taken = true;

        if (item->obj.status != OBJ_ACTIVE) {
            continue;
        }
        dist2 = SQ(item->obj.pos.x - a->obj.pos.x) + SQ(item->obj.pos.y - a->obj.pos.y) +
                SQ(item->obj.pos.z - a->obj.pos.z);
        if (dist2 > SQ(220.0f)) {
            continue;
        }
        switch (item->obj.id) {
            case OBJ_ITEM_LASERS:
                sTwinLaser[i] = true;
                break;
            case OBJ_ITEM_BOMB:
                sBombs[i]++;
                break;
            case OBJ_ITEM_SILVER_RING:
            case OBJ_ITEM_SILVER_STAR:
            case OBJ_ITEM_GOLD_RING:
            case OBJ_ITEM_WING_REPAIR: {
                s32 heal = (item->obj.id == OBJ_ITEM_SILVER_RING) ? 32 : 96;
                s32 team = SFModGame_TeamShieldIndex(a->aiType);

                if ((team >= 0) && (gTeamShields[team] > 0)) {
                    gTeamShields[team] = MIN(gTeamShields[team] + heal, 255);
                } else if (SFModGame_IsStarWolf(a->aiType)) {
                    a->health = MIN(a->health + heal / 2, MAX(sMaxHealth[i], a->health));
                }
                break;
            }
            default:
                taken = false;
                break;
        }
        if (taken) {
            AUDIO_PLAY_SFX(NA_SE_SHIELD_RING_M, a->sfxSource, 4);
            Object_Kill(&item->obj, item->sfxSource);
            printf("[SFGame] actor %d (ai %d) took item %d\n", i, a->aiType, item->obj.id);
            fflush(stdout);
        }
    }

    // a smart bomb on the current target when it is close in front
    if ((sBombs[i] > 0) && (sBombTimer[i]-- <= 0) && (a->aiIndex >= 0)) {
        Vec3f tgt;
        f32 dist2;

        sBombTimer[i] = 90;
        if (a->aiIndex == AI360_FOX) {
            tgt.x = gPlayer[0].pos.x;
            tgt.y = gPlayer[0].pos.y;
            tgt.z = gPlayer[0].trueZpos;
        } else if ((a->aiIndex < SFGAME_ACTORS) && (gActors[a->aiIndex].obj.status == OBJ_ACTIVE)) {
            tgt = gActors[a->aiIndex].obj.pos;
        } else {
            return;
        }
        dist2 = SQ(tgt.x - a->obj.pos.x) + SQ(tgt.y - a->obj.pos.y) + SQ(tgt.z - a->obj.pos.z);
        if ((dist2 < SQ(1800.0f)) && (SFModGame_RandF() < 0.25f)) {
            sBombs[i]--;
            if (a->aiIndex == AI360_FOX) {
                // a burst of lasers from Star Wolf
                for (n = 0; n < 5; n++) {
                    SFModGame_FannedLaser(a->obj.pos.x, a->obj.pos.y, a->obj.pos.z, (n - 2) * 4.0f);
                }
            } else {
                Actor* t = &gActors[a->aiIndex];

                func_effect_8007D0E0(t->obj.pos.x, t->obj.pos.y, t->obj.pos.z, 8.0f);
                t->dmgType = DMG_EXPLOSION;
                t->damage = 30;
                t->dmgSource = a->aiType + NPC_SHOT_ID + 1; // like a hit by that pilot's laser
                AUDIO_PLAY_SFX(NA_SE_EN_EXPLOSION_S, t->sfxSource, 4);
            }
        }
    }
}

static void SFModGame_UpdateRules(void);

bool SFModGame_ActorHasTwinLaser(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 i = a - gActors;

    return gSFRun.active && (i >= 0) && (i < SFGAME_ACTORS) && sTwinLaser[i];
}

static void SFModGame_CheckpointUpdate(void);
static void SFModGame_BossPracticeUpdate(void);
static bool sBossTimerDone = false; // boss practice: the event timer jumped in this level (All-Range Mode)

// tests only: SFMOD_TEST_ITEMS=<letters> puts one power-up per 2 s right on Fox from frame 300 on
// (g gold ring, s silver ring, S silver star, l laser, b bomb)
static void SFModGame_TestItems(void) {
    static const char* sItems = NULL;
    static bool sRead = false;
    static s32 sNext = 0;
    s32 id;
    s32 i;

    if (!sRead) {
        sRead = true;
        sItems = getenv("SFMOD_TEST_ITEMS");
    }
    if ((sItems == NULL) || (sItems[sNext] == '\0') || (gPlayer[0].state != PLAYERSTATE_ACTIVE) ||
        (gGameFrameCount < 300) || ((gGameFrameCount % 60) != 0)) {
        return;
    }
    switch (sItems[sNext++]) {
        case 'g':
            id = OBJ_ITEM_GOLD_RING;
            break;
        case 's':
            id = OBJ_ITEM_SILVER_RING;
            break;
        case 'S':
            id = OBJ_ITEM_SILVER_STAR;
            break;
        case 'l':
            id = OBJ_ITEM_LASERS;
            break;
        default:
            id = OBJ_ITEM_BOMB;
            break;
    }
    for (i = 0; i < ARRAY_COUNT(gItems); i++) {
        if (gItems[i].obj.status == OBJ_FREE) {
            Item_Initialize(&gItems[i]);
            gItems[i].obj.status = OBJ_INIT;
            gItems[i].obj.id = id;
            gItems[i].obj.pos.x = gPlayer[0].pos.x;
            gItems[i].obj.pos.y = gPlayer[0].pos.y;
            gItems[i].obj.pos.z = gPlayer[0].trueZpos;
            Object_SetInfo(&gItems[i].info, id);
            printf("[SFGame] frame %d: test item %d on Fox\n", gGameFrameCount, id);
            fflush(stdout);
            break;
        }
    }
}

void SFModGame_Update(void) {
    SFModGame_TestItems();
    SFModGame_CheckpointUpdate();
    SFModGame_BossPracticeUpdate();
    s32 i;

    if (!gSFRun.active || gVersusMode || (gPlayer == NULL)) {
        return;
    }
    SFModGame_UpdateRules();
    if (sStoryAIDebug && ((gGameFrameCount % 300) == 0)) {
        printf("[SFGame] frame %d: Fox shields %d lives %d state %d, team %d %d %d, Star Wolf %d %d %d %d (health "
               "%d %d %d %d)\n",
               gGameFrameCount, gPlayer[0].shields, gLifeCount[0], gPlayer[0].state, gTeamShields[TEAM_ID_FALCO],
               gTeamShields[TEAM_ID_SLIPPY], gTeamShields[TEAM_ID_PEPPY], gStarWolfTeamAlive[0],
               gStarWolfTeamAlive[1], gStarWolfTeamAlive[2], gStarWolfTeamAlive[3], gActors[4].health,
               gActors[5].health, gActors[6].health, gActors[7].health);
        // the dogfighters: status, state, target, position, distance to Fox
        for (i = 1; i <= 7; i++) {
            Actor* a = &gActors[i];

            printf("[SFGame]   actor %d: status %d id %d aiType %d state %d aiIndex %d pos %.0f %.0f %.0f dist %.0f "
                   "draw %d\n",
                   i, a->obj.status, a->obj.id, a->aiType, a->state, a->aiIndex, a->obj.pos.x, a->obj.pos.y,
                   a->obj.pos.z,
                   sqrtf(SQ(a->obj.pos.x - gPlayer[0].pos.x) + SQ(a->obj.pos.y - gPlayer[0].pos.y) +
                         SQ(a->obj.pos.z - gPlayer[0].trueZpos)),
                   a->info.drawType);
        }
        fflush(stdout);
    }
    if (sStoryAIDebug) {
        // the team in boss fights: how close does it get to Fox?
        static f32 sTeamMinDist = 1e9f;
        static f32 sTeamBossDist = 1e9f;
        static s32 sTeamSeen = 0;
        f32 d;

        for (i = 0; i < 6; i++) {
            Actor* a = &gActors[i];
            if ((a->obj.status == OBJ_ACTIVE) && (a->obj.id == OBJ_ACTOR_TEAM_BOSS)) {
                d = sqrtf(SQ(a->obj.pos.x - gPlayer[0].pos.x) + SQ(a->obj.pos.y - gPlayer[0].pos.y) +
                          SQ(a->obj.pos.z - gPlayer[0].trueZpos));
                sTeamMinDist = MIN(sTeamMinDist, d);
                if (gBosses[0].obj.status == OBJ_ACTIVE) {
                    d = sqrtf(SQ(a->obj.pos.x - gBosses[0].obj.pos.x) + SQ(a->obj.pos.z - gBosses[0].obj.pos.z));
                    sTeamBossDist = MIN(sTeamBossDist, d);
                }
                sTeamSeen++;
            }
        }
        if (((gGameFrameCount % 60) == 0) && (sTeamSeen > 0)) {
            printf("[SFGame] team boss: closest to Fox %.0f, closest to the boss %.0f, Fox to the boss %.0f\n",
                   sTeamMinDist, sTeamBossDist,
                   (gBosses[0].obj.status == OBJ_ACTIVE)
                       ? sqrtf(SQ(gBosses[0].obj.pos.x - gPlayer[0].pos.x) + SQ(gBosses[0].obj.pos.z - gPlayer[0].trueZpos))
                       : -1.0f);
            for (i = 0; i < 6; i++) {
                Actor* a = &gActors[i];
                if ((a->obj.status == OBJ_ACTIVE) && (a->obj.id == OBJ_ACTOR_TEAM_BOSS)) {
                    printf("    team %d: pos %.0f %.0f %.0f target %.0f %.0f %.0f state %d w48 %d cam-rel %.0f %.0f %.0f\n",
                           a->aiType, a->obj.pos.x, a->obj.pos.y, a->obj.pos.z, a->fwork[4], a->fwork[5], a->fwork[6],
                           a->state, a->work_048, a->obj.pos.x - gPlayCamEye.x, a->obj.pos.y - gPlayCamEye.y,
                           a->obj.pos.z + gPathProgress - gPlayCamEye.z);
                }
            }
            printf("    boss %.0f %.0f %.0f fox %.0f %.0f %.0f cam %.0f %.0f %.0f at %.0f %.0f %.0f path %.0f\n",
                   gBosses[0].obj.pos.x, gBosses[0].obj.pos.y, gBosses[0].obj.pos.z, gPlayer[0].pos.x,
                   gPlayer[0].pos.y, gPlayer[0].trueZpos, gPlayCamEye.x, gPlayCamEye.y, gPlayCamEye.z, gPlayCamAt.x,
                   gPlayCamAt.y, gPlayCamAt.z, gPathProgress);
            fflush(stdout);
            sTeamMinDist = sTeamBossDist = 1e9f;
            sTeamSeen = 0;
        }
    }
    for (i = 0; i < SFGAME_ACTORS; i++) {
        Actor* a = &gActors[i];

        if (a->obj.status != OBJ_ACTIVE) {
            sPrevStatus[i] = a->obj.status;
            continue;
        }
        SFModGame_TrackActor(i);
        if (SFModGame_Medium()) {
            SFModGame_UpdateNewShooter(i);
        }
        if (a->obj.id == OBJ_ACTOR_ALLRANGE) {
            SFModGame_UpdatePowerUps(i);
        }
    }
    if (SFModGame_Medium()) {
        SFModGame_FireReplays();
    }
    SFModBoss_Update();
    if (sFireDebug) {
        s32 used = 0;

        for (i = 0; i < ARRAY_COUNT(gEffects); i++) {
            if (gEffects[i].obj.status != OBJ_FREE) {
                used++;
            }
        }
        sEffectsPeak = MAX(sEffectsPeak, used);
    }
    if (sFireDebug && ((gGameFrameCount % 300) == 0)) {
        s32 synth = 0;

        for (i = 0; i < SFGAME_ACTORS; i++) {
            if ((gActors[i].obj.status == OBJ_ACTIVE) && (sSynth[i] == SFSYNTH_YES)) {
                synth++;
            }
        }
        printf("[SFFire] frame %d: own shots %d, replays %d, new shooters' shots %d, extra bullets %d, new shooters "
               "now %d, effects peak %d, extra lost %d\n",
               gGameFrameCount, sFireStats[0], sFireStats[1], sFireStats[2], sFireStats[3], synth, sEffectsPeak,
               sFireLost);
        fflush(stdout);
        memset(sFireStats, 0, sizeof(sFireStats));
        sEffectsPeak = sFireLost = 0;
    }
}

// Boss fights: Falco, Slippy and Peppy only fly around the boss there (they hardly hurt it), and they
// get rammed or fly into Fox's line of fire. With the setting on they keep out of the way: on rails
// out of sight behind Fox, in All-Range Mode on a wide circle far from the fight. They still talk on
// the radio and join Fox again when the boss is beaten.
void SFModGame_TeamBossHold(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    Player* pl = &gPlayer[0];
    f32 side;

    if (gVersusMode || ((a->state != 0) && (a->state != 1)) || (pl->state == PLAYERSTATE_LEVEL_COMPLETE)) {
        return; // 2: flies along at the end, 3: retreats, 7: Slippy's scene on Titania
    }
    // Medium/Hard: fighters of the mod around (Corneria's Granga fight) - the team takes them on
    if (SFModBoss_TeamFightsFighters(a)) {
        return;
    }
    if (!SFMod_TeamStaysBack() || SFModBoss_TeamAttacksBoss()) {
        return;
    }
    switch (gCurrentLevel) {
        case LEVEL_FORTUNA:
        case LEVEL_KATINA:
        case LEVEL_BOLSE:
        case LEVEL_SECTOR_Z:
        case LEVEL_VENOM_2:
        case LEVEL_TITANIA:
        case LEVEL_VENOM_ANDROSS:
        case LEVEL_TRAINING:
            return; // missions where the team fights along or has its own scenes
        default:
            break;
    }
    side = (a->aiType - 2) * 700.0f; // Falco left, Slippy in the middle, Peppy right
    a->iwork[0] = 0;                 // no shooting
    if (gLevelMode == LEVELMODE_ON_RAILS) {
        a->obj.pos.x = pl->pos.x + side;
        a->obj.pos.y = pl->pos.y + 500.0f;
        a->obj.pos.z = pl->trueZpos + 3000.0f;
        a->vel.x = a->vel.y = a->vel.z = 0.0f;
        a->fwork[4] = a->obj.pos.x;
        a->fwork[5] = a->obj.pos.y;
        a->fwork[6] = a->obj.pos.z - 2000.0f; // keep looking ahead
    } else {
        // circle high above the fight, far around the boss: always a bit ahead on the own side of the
        // circle, so nobody crosses the fight on the way out (the circle stays inside the area the
        // team may fly in, see ActorTeamBoss_Update, Corneria's 8000 being the smallest)
        f32 cx = 0.0f;
        f32 cy = 0.0f;
        f32 cz = 0.0f;
        f32 angle;

        if (gBosses[0].obj.status == OBJ_ACTIVE) {
            cx = CLAMP(gBosses[0].obj.pos.x, -2000.0f, 2000.0f);
            cy = gBosses[0].obj.pos.y;
            cz = CLAMP(gBosses[0].obj.pos.z, -2000.0f, 2000.0f);
        }
        angle = Math_Atan2F(a->obj.pos.x - cx, a->obj.pos.z - cz) + 25.0f * M_DTOR;
        a->fwork[4] = cx + sinf(angle) * 5500.0f;
        a->fwork[5] = ((gLevelType == LEVELTYPE_PLANET) ? gGroundHeight : cy) + 2500.0f;
        a->fwork[6] = cz + cosf(angle) * 5500.0f;
    }
}

/* ------------------------------------------------------------------------------------------------
 * Dogfights in All-Range Mode (Star Wolf, the team): who fights whom
 *
 * In the original every Star Wolf pilot hunts one of Star Fox, the hunted one flees until Fox helps,
 * and whoever lost his opponent just flies around. From level 2 on both sides pick their fights like
 * pilots who know what they're doing: the team helps Fox first, then each other, and fights back;
 * Star Wolf goes for Fox and their rivals, helps each other and comes back after fleeing. The higher
 * the level, the more often and the quicker. (Katina, Sector Z and the training keep their scripts.)
 * ------------------------------------------------------------------------------------------------ */

static const s32 sTargetInterval[8] = { 1, 1, 120, 100, 80, 60, 45, 30 };
static const s32 sTargetCommit[8] = { 0, 0, 240, 210, 180, 150, 120, 100 }; // frames before switching again
static s32 sTargetSince[ARRAY_COUNT(gActors)];
static const f32 sTargetInitiative[8] = { 0.0f, 0.0f, 0.35f, 0.5f, 0.65f, 0.8f, 0.9f, 1.0f };
static const f32 sTargetHelp[8] = { 0.0f, 0.0f, 0.15f, 0.25f, 0.4f, 0.55f, 0.7f, 0.85f };

// the Star Wolf pilot who has it in for this member of Star Fox
static s32 SFModGame_Rival(s32 aiType) {
    switch (aiType) {
        case AI360_LEON:
            return AI360_FALCO;
        case AI360_PIGMA:
            return AI360_PEPPY;
        case AI360_ANDREW:
            return AI360_SLIPPY;
        case AI360_WOLF:
            return AI360_FOX;
        default:
            return -1;
    }
}

// in the fight (not arriving, leaving or a missile)
static bool SFModGame_ActorFights(Actor* o) {
    return (o->obj.status == OBJ_ACTIVE) && (o->obj.id == OBJ_ACTOR_ALLRANGE) && (o->state != SF360_STATE_ARRIVE) &&
           (o->state != SF360_STATE_1) && (o->state != SF360_STATE_MISSILE) && (o->state != SF360_STATE_RETREAT) &&
           (o->aiType < AI360_GREAT_FOX);
}

static bool SFModGame_FoxFlies(void) {
    return (gPlayer[0].state == PLAYERSTATE_ACTIVE) || (gPlayer[0].state == PLAYERSTATE_U_TURN);
}

static bool SFModGame_ValidTarget(s32 t, bool ally) {
    Actor* o;

    if (ally) {
        if ((t < AI360_WOLF) || (t >= AI360_GREAT_FOX) || (t == AI360_KATT) || (t == AI360_BILL)) {
            return false;
        }
        o = &gActors[t];
        // Star Wolf, or an enemy fighter (Katina's own fighters use the same numbers)
        return SFModGame_ActorFights(o) &&
               (SFModGame_IsStarWolf(o->aiType) || ((o->aiType >= AI360_ENEMY) && (o->animFrame != 1)));
    }
    if (t == AI360_FOX) {
        return SFModGame_FoxFlies();
    }
    if ((t < AI360_FALCO) || (t > AI360_PEPPY)) {
        return false;
    }
    return SFModGame_ActorFights(&gActors[t]) && (gTeamShields[t] > 0);
}

static void SFModGame_TargetPos(s32 t, Vec3f* pos) {
    if (t == AI360_FOX) {
        pos->x = gPlayer[0].pos.x;
        pos->y = gPlayer[0].pos.y;
        pos->z = gPlayer[0].trueZpos;
    } else {
        *pos = gActors[t].obj.pos;
    }
}

// is Fox (who = AI360_FOX) or an actor on this one's tail?
static bool SFModGame_Chases(s32 who, s32 victim) {
    Vec3f a;
    Vec3f b;
    Vec3f vel;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;
    f32 speed;

    if (who != AI360_FOX) {
        return SFModGame_ActorFights(&gActors[who]) && (gActors[who].state == SF360_STATE_CHASE) &&
               (gActors[who].aiIndex == victim);
    }
    if (!SFModGame_FoxFlies()) {
        return false;
    }
    SFModGame_TargetPos(AI360_FOX, &a);
    SFModGame_TargetPos(victim, &b);
    vel = gPlayer[0].vel;
    dx = b.x - a.x;
    dy = b.y - a.y;
    dz = b.z - a.z;
    dist = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
    speed = sqrtf(SQ(vel.x) + SQ(vel.y) + SQ(vel.z));
    return (dist < 2500.0f) && (dist > 1.0f) && (speed > 1.0f) &&
           (((dx * vel.x + dy * vel.y + dz * vel.z) / (dist * speed)) > 0.9f);
}

// how much the actor wants to fight this one
static f32 SFModGame_TargetScore(Actor* a, s32 t, bool ally) {
    Vec3f p;
    f32 score;
    s32 i;

    SFModGame_TargetPos(t, &p);
    score = 3000.0f / (sqrtf(SQ(p.x - a->obj.pos.x) + SQ(p.y - a->obj.pos.y) + SQ(p.z - a->obj.pos.z)) + 500.0f);
    if (ally) {
        Actor* o = &gActors[t];

        if (o->state == SF360_STATE_CHASE) {
            if (o->aiIndex == AI360_FOX) {
                score += (gPlayer[0].shields < 128) ? 6.0f : 4.0f; // Fox needs help
            } else if ((o->aiIndex >= AI360_FALCO) && (o->aiIndex <= AI360_PEPPY) && (o->aiIndex != a->index)) {
                score += (gTeamShields[o->aiIndex] < 100) ? 3.5f : 2.5f; // a teammate needs help
            } else if (o->aiIndex == a->index) {
                score += 2.0f; // turn the tables
            }
        }
        if (SFModGame_IsStarWolf(o->aiType)) {
            score += 0.5f;
        }
        // spread out
        for (i = AI360_FALCO; i <= AI360_PEPPY; i++) {
            if ((i != a->index) && SFModGame_Chases(i, t) && (o->aiIndex != AI360_FOX)) {
                score -= 1.5f;
            }
        }
    } else {
        if (t == AI360_FOX) {
            score += (a->aiType == AI360_WOLF) ? 5.0f : 2.5f;
        } else {
            score += 2.0f;
            if (gTeamShields[t] < 80) {
                score += 1.0f; // finish it off
            }
        }
        if (SFModGame_Rival(a->aiType) == t) {
            score += 2.0f;
        }
        // help each other: the one on a Star Wolf pilot's tail
        for (i = AI360_WOLF; i <= AI360_ANDREW; i++) {
            if ((i != a->index) && SFModGame_ActorFights(&gActors[i]) && SFModGame_Chases(t, i)) {
                score += 2.5f;
            }
        }
    }
    return score;
}

void SFModGame_StoryTargets(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 level = SFModGame_AILevel(a);
    bool ally;
    bool hasTarget;
    s32 best = -1;
    f32 bestScore = -1000.0f;
    s32 i;

    if (!gSFRun.active || gVersusMode || (level <= 1) || (gLevelMode != LEVELMODE_ALL_RANGE) ||
        (gCurrentLevel == LEVEL_TRAINING) || (gCurrentLevel == LEVEL_KATINA)) {
        return;
    }
    if ((a->aiType < AI360_FALCO) || (a->aiType > AI360_ANDREW) || ((a - gActors) != a->aiType) ||
        ((a->state != SF360_STATE_CHASE) && (a->state != SF360_STATE_ROAM))) {
        return;
    }
    if ((gCurrentLevel == LEVEL_SECTOR_Z) && SFModGame_IsAlly(a->aiType)) {
        return; // Sector Z: the team keeps the level's script (the missiles), Star Wolf (Hard) picks its targets
    }
    if ((gActors[0].state != SF360_STATE_CHASE) || !SFModGame_FoxFlies()) {
        return; // events, cutscenes
    }
    ally = SFModGame_IsAlly(a->aiType);
    if (ally && (gTeamShields[a->aiType] <= 0)) {
        return;
    }
    if (((gGameFrameCount + a->aiType * 7) % sTargetInterval[level]) != 0) {
        return;
    }

    for (i = 0; i < AI360_GREAT_FOX; i++) {
        f32 score;

        if ((i == a->aiType) || !SFModGame_ValidTarget(i, ally)) {
            continue;
        }
        score = SFModGame_TargetScore(a, i, ally);
        if (score > bestScore) {
            bestScore = score;
            best = i;
        }
    }
    if (best < 0) {
        return;
    }
    hasTarget = (a->state == SF360_STATE_CHASE) && SFModGame_ValidTarget(a->aiIndex, ally);
    if (hasTarget) {
        // stick to a fight for a while, switch only for a clearly better one (helping Fox, ...)
        if ((best == a->aiIndex) || ((gGameFrameCount - sTargetSince[a->aiType]) < sTargetCommit[level]) ||
            (bestScore < SFModGame_TargetScore(a, a->aiIndex, ally) + 2.5f) ||
            (SFModGame_RandF() >= sTargetHelp[level])) {
            return;
        }
    } else if (SFModGame_RandF() >= sTargetInitiative[level]) {
        return;
    }
    if ((best == AI360_FOX) && gPlayer[0].somersault) {
        return; // not while Fox loops (it would fall for it again at once: the original gives up for 10 s)
    }
    if (sStoryAIDebug) {
        printf("[SFGame] %d now fights %d (score %.1f, had %d in state %d)\n", a->aiType, best, bestScore, a->aiIndex,
               a->state);
        fflush(stdout);
    }
    if (best != a->aiIndex) {
        a->iwork[4] = 0; // (frames on the target's tail)
    }
    a->aiIndex = best;
    a->state = SF360_STATE_CHASE;
    a->iwork[2] = AI360_FOX;
    a->counter_04E = 0;
    sTargetSince[a->aiType] = gGameFrameCount;
}

// Wolf's "What the heck?!" when Fox shakes him off with a loop: once a loop (a loop takes less than 3 s)
static s32 sHeckFrame = -1000;

// Medium/Hard: power-ups that heal Fox (silver ring, gold ring, silver star) heal the team too; the third gold ring
// extends Fox's shields to 383 and the team's with them (Play_GetMaxShields: for this mission)
static s32 SFModGame_TeamMaxShields(void) {
    return (gSFRun.active && !gVersusMode && SFModGame_Medium()) ? Play_GetMaxShields() : 255;
}

void SFModGame_HealTeam(int32_t amount) {
    s32 max = SFModGame_TeamMaxShields();
    s32 i;

    if (!gSFRun.active || gVersusMode || !SFModGame_Medium() || (gCurrentLevel == LEVEL_TRAINING)) {
        return;
    }
    for (i = TEAM_ID_FALCO; i <= TEAM_ID_PEPPY; i++) {
        if (gTeamShields[i] > 0) {
            gTeamShields[i] = MIN(gTeamShields[i] + amount, max);
        }
    }
    if (sStoryAIDebug) {
        printf("[SFGame] frame %d: team healed by %d (max %d): %d %d %d\n", gGameFrameCount, amount, max,
               gTeamShields[TEAM_ID_FALCO], gTeamShields[TEAM_ID_SLIPPY], gTeamShields[TEAM_ID_PEPPY]);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------------------------------------------
 * After a death (story and gauntlet, every difficulty) the player chooses how to go on from the last checkpoint:
 *  - with the power-ups he had at the checkpoint (laser, bombs) and full shields (the original: single laser, 3 bombs)
 *  - or with the hyper laser, 9 bombs and the whole team repaired (100%), but the total hits of the run are halved
 * The power-ups are noted at the start of every level and whenever a checkpoint is passed.
 * ------------------------------------------------------------------------------------------------ */

enum { SFDEATH_NONE, SFDEATH_CHOOSING, SFDEATH_CHOSEN };

static void SFModGame_HudText(s32 y, f32 scale, const char* text);

static s32 sDeathState = SFDEATH_NONE;
static s32 sDeathCursor;
static s32 sDeathChoice;
static s32 sDeathStickWait;
static s32 sCpLaser = LASERS_SINGLE; // power-ups at the last checkpoint (or the start of the level)
static s32 sCpBombs = 3;
static bool sCpPending;              // note them once the player is under way
static f32 sCpPath;
static s32 sCpLoad;
static s32 sCpAllRange;

static bool SFModGame_DeathChoiceOn(void) {
    return gSFRun.active && !gVersusMode && (gSFRun.mode != SFGAME_PRACTICE) && (gCurrentLevel != LEVEL_TRAINING);
}

static void SFModGame_NoteCheckpoint(const char* why) {
    sCpLaser = gLaserStrength[0];
    sCpBombs = gBombCount[0];
    sCpPath = gSavedPathProgress;
    sCpLoad = gSavedObjectLoadIndex;
    sCpAllRange = gAllRangeCheckpoint;
    if (sStoryAIDebug) {
        printf("[SFGame] frame %d: power-ups noted (%s): laser %d, bombs %d\n", gGameFrameCount, why, sCpLaser,
               sCpBombs);
        fflush(stdout);
    }
}

// SFModGame_Update: note the power-ups, give the chosen ones after a restart
static void SFModGame_CheckpointUpdate(void) {
    Player* pl = &gPlayer[0];
    bool underWay = (pl->state == PLAYERSTATE_LEVEL_INTRO) || (pl->state == PLAYERSTATE_ACTIVE);

    if (!SFModGame_DeathChoiceOn()) {
        return;
    }
    if (sDeathState == SFDEATH_CHOSEN) {
        if (!underWay) {
            return;
        }
        sDeathState = SFDEATH_NONE;
        if (sDeathChoice == 0) {
            gLaserStrength[0] = sCpLaser;
            gBombCount[0] = sCpBombs;
        } else {
            gLaserStrength[0] = LASERS_HYPER;
            gBombCount[0] = 9;
        }
        pl->shields = Play_GetMaxShields();
        printf("[SFGame] after the death: %s (laser %d, bombs %d, total hits %d, mission hits %d)\n",
               (sDeathChoice == 0) ? "power-ups from the checkpoint" : "hyper laser, 9 bombs, team repaired",
               gLaserStrength[0], gBombCount[0], gTotalHits, gHitCount);
        fflush(stdout);
        return;
    }
    if (sCpPending) {
        if (underWay) {
            sCpPending = false;
            SFModGame_NoteCheckpoint("level start");
        }
        return;
    }
    if (underWay && ((gSavedPathProgress != sCpPath) || (gSavedObjectLoadIndex != sCpLoad) ||
                     (gAllRangeCheckpoint != sCpAllRange))) {
        SFModGame_NoteCheckpoint("checkpoint");
    }
}

bool SFModGame_DeathChoiceWait(void) {
    OSContPad* press = &gControllerPress[gMainController];
    s32 stickY = press->stick_y;
    s32 i;

    if (!SFModGame_DeathChoiceOn() || (gFadeoutType != 7) || (gLifeCount[gPlayerNum] < 0)) {
        return false;
    }
    if (sDeathState == SFDEATH_CHOSEN) {
        return false;
    }
    if (sDeathState == SFDEATH_NONE) {
        sDeathState = SFDEATH_CHOOSING;
        sDeathCursor = 0;
        sDeathStickWait = 15; // a stick still held from the crash doesn't move the cursor at once
    }
    if (sDeathStickWait > 0) {
        sDeathStickWait--;
    } else if ((stickY > 40) || (press->button & U_JPAD)) {
        sDeathCursor = 0;
        sDeathStickWait = 8;
    } else if ((stickY < -40) || (press->button & D_JPAD)) {
        sDeathCursor = 1;
        sDeathStickWait = 8;
    }
    if (!(press->button & (A_BUTTON | START_BUTTON))) {
        return true;
    }
    press->button &= ~(A_BUTTON | START_BUTTON);
    sDeathChoice = sDeathCursor;
    sDeathState = SFDEATH_CHOSEN;
    AUDIO_PLAY_SFX(NA_SE_DECIDE, gDefaultSfxSource, 4);
    if (sDeathChoice == 1) {
        // the restart takes the hits and the team from the checkpoint
        gTotalHits /= 2;
        gSavedHitCount /= 2;
        for (i = TEAM_ID_FALCO; i <= TEAM_ID_PEPPY; i++) {
            gSavedTeamShields[i] = 255;
        }
    }
    return false;
}

void SFModGame_DrawOverFill(void) {
    char text[48];
    s32 i;

    if ((sDeathState != SFDEATH_CHOOSING) || (gGameState != GSTATE_PLAY) || (gFillScreenAlpha < 255)) {
        return;
    }
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83);
    gDPSetPrimColor(gMasterDisp++, 0, 0, 255, 255, 255, 255);
    SFModGame_HudText(70, 1.0f, "CONTINUE FROM THE CHECKPOINT");
    for (i = 0; i < 2; i++) {
        bool on = (sDeathCursor == i);
        s32 y = 104 + i * 34;

        if (on && ((gGameFrameCount % 20) < 14)) {
            gDPSetPrimColor(gMasterDisp++, 0, 0, 255, 255, 0, 255);
        } else {
            gDPSetPrimColor(gMasterDisp++, 0, 0, on ? 200 : 110, on ? 200 : 110, on ? 0 : 110, 255);
        }
        if (i == 0) {
            SFModGame_HudText(y, 1.0f, "POWER-UPS FROM THE CHECKPOINT");
        } else {
            SFModGame_HudText(y, 1.0f, "HYPER LASER - 9 BOMBS - TEAM REPAIRED");
            snprintf(text, sizeof(text), "TOTAL HITS %d BECOME %d", gTotalHits + gSavedHitCount,
                     (gTotalHits / 2) + (gSavedHitCount / 2));
            SFModGame_HudText(y + 12, 0.85f, text);
        }
    }
    gDPSetPrimColor(gMasterDisp++, 0, 0, 160, 160, 160, 255);
    SFModGame_HudText(186, 0.85f, "A: OK");
    gDPSetTextureFilter(gMasterDisp++, G_TF_BILERP);
}

void SFModGame_OnInitLevel(void) {
    s32 i;

    sBossTimerDone = false;

    if (sDeathState != SFDEATH_CHOSEN) {
        sCpPending = true; // a level starts: note its power-ups once Fox is under way
    }

    // extended shields (the three gold rings) only last for the mission, like Fox's
    for (i = TEAM_ID_FALCO; i <= TEAM_ID_PEPPY; i++) {
        gTeamShields[i] = MIN(gTeamShields[i], 255);
        gSavedTeamShields[i] = MIN(gSavedTeamShields[i], 255);
    }
}

int32_t SFModGame_TeamShieldBar(int32_t shields) {
    s32 max = SFModGame_TeamMaxShields();

    if ((shields <= 0) || (max <= 255)) {
        return shields;
    }
    return (shields * 255) / max;
}

// Star Wolf's intro lines by encounter (story and gauntlet; practice keeps each level's own): the first encounter of
// a playthrough has Fortuna's lines, every later one Bolse's ("Star Wolf again?!"), Venom 2 its own
void SFModGame_OnStarWolfMet(void) {
    if (gSFRun.active && (gCurrentLevel >= 0) && (gCurrentLevel < 32)) {
        gSFRun.wolfMetLevels |= 1u << gCurrentLevel;
    }
}

uint16_t* SFModGame_WolfIntroLine(int32_t who, uint16_t* original) {
    static char* const sFortuna[] = { gMsg_ID_9250, gMsg_ID_9260, gMsg_ID_9270, gMsg_ID_9280, gMsg_ID_9285 };
    static char* const sBolse[] = { gMsg_ID_11100, gMsg_ID_11110, gMsg_ID_11120, gMsg_ID_11130, gMsg_ID_11241 };
    s32 met = 0;
    s32 i;

    if (!gSFRun.active || (gSFRun.mode == SFGAME_PRACTICE) || (gCurrentLevel == LEVEL_VENOM_2) || (who < 0) ||
        (who > 4)) {
        return original;
    }
    for (i = 0; i < 32; i++) {
        if (gSFRun.wolfMetLevels & (1u << i)) {
            met++;
        }
    }
    if (sStoryAIDebug) {
        printf("[SFGame] Star Wolf intro line %d: encounter %d (%s)\n", who, met, (met <= 1) ? "Fortuna" : "Bolse");
        fflush(stdout);
    }
    if (met <= 1) {
        if ((who == 2) && (gTeamShields[TEAM_ID_PEPPY] > 0)) {
            return (u16*) gMsg_ID_9275; // "Peppy! Long time no see!"
        }
        return (u16*) sFortuna[who];
    }
    return (u16*) sBolse[who];
}

// Star Wolf crashing into something (a tower, a mountain, another plane): in the original the pilot goes down at
// once. Now he takes the damage Fox would take (40, expert mode 80), at most once in 20 frames, and breaks away.
static u32 sCrashReady[SFGAME_ACTORS];

bool SFModGame_StarWolfCrash(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 i = a->index;

    if ((i < 0) || (i >= SFGAME_ACTORS) || !SFModGame_IsStarWolf(a->aiType)) {
        return false;
    }
    a->dmgType = DMG_NONE;
    if ((s32) (gGameFrameCount - sCrashReady[i]) < 0) {
        return true;
    }
    sCrashReady[i] = gGameFrameCount + 20;
    a->dmgType = DMG_BEAM;
    a->damage = gExpertMode ? 80 : 40;
    if (a->state < 7) {
        a->iwork[16] = 9; // break away
    }
    if (sStoryAIDebug) {
        printf("[SFGame] frame %d: %d crashed (health %d)\n", gGameFrameCount, a->aiType, a->health);
        fflush(stdout);
    }
    return true;
}

// Star Wolf: loops and U-turns share a cooldown of 10 s per pilot (every encounter, every difficulty). Called right
// before a queued maneuver (iwork[16]) becomes the actor's state: a blocked one is dropped.
static u32 sManeuverReady[SFGAME_ACTORS]; // gGameFrameCount from which the pilot may loop or turn again
static u32 sManeuverSerial[SFGAME_ACTORS];

void SFModGame_ManeuverCooldown(void* actorPtr) {
    Actor* a = (Actor*) actorPtr;
    s32 i = a->index;

    if ((i < 0) || (i >= SFGAME_ACTORS) || !SFModGame_IsStarWolf(a->aiType) || (a->state >= 7) ||
        ((a->iwork[16] != 7) && (a->iwork[16] != 8))) {
        return;
    }
    SFModGame_TrackActor(i);
    if (sManeuverSerial[i] != sSerial[i]) {
        // a new pilot in this slot (a new encounter): no cooldown yet
        sManeuverSerial[i] = sSerial[i];
        sManeuverReady[i] = gGameFrameCount;
    }
    if ((s32) (gGameFrameCount - sManeuverReady[i]) < 0) {
        a->iwork[16] = 0;
        return;
    }
    sManeuverReady[i] = gGameFrameCount + 300;
    if (sStoryAIDebug) {
        printf("[SFGame] frame %d: %d %s\n", gGameFrameCount, a->aiType, (a->iwork[16] == 7) ? "loops" : "turns");
        fflush(stdout);
    }
}

bool SFModGame_OncePerSomersault(void) {
    if ((u32) (gGameFrameCount - sHeckFrame) < 90) {
        if (sStoryAIDebug) {
            printf("[SFGame] frame %d: Wolf: \"What the heck\" left out\n", gGameFrameCount);
            fflush(stdout);
        }
        return false;
    }
    sHeckFrame = gGameFrameCount;
    if (sStoryAIDebug) {
        printf("[SFGame] frame %d: Wolf: \"What the heck\"\n", gGameFrameCount);
        fflush(stdout);
    }
    return true;
}

// Medium and Hard: the team takes less damage (better pilots dodge more, also in the scripted scenes of the
// missions on rails): -6% per AI level above 1, Medium (level 4) -18%, Hard (level 7) -36%
int32_t SFModGame_ScaleTeamDamage(int32_t damage) {
    s32 d = SFModGame_Difficulty();
    s32 level = (d >= SFDIFF_HARD) ? 7 : ((d >= SFDIFF_MEDIUM) ? 4 : 1);

    if (!gSFRun.active || gVersusMode || (level <= 1) || (damage <= 0)) {
        return damage;
    }
    return SFModGame_RoundRandom(damage * (1.0f - 0.06f * (level - 1)));
}

// The new AI in the dogfights (Medium and Hard): Star Wolf and the team on level 4 / 7, the other fighters on
// level 7 (SFModGame_AILevel). Easy keeps the original AI.
bool SFModGame_StoryAI(void* actorPtr, bool fighting, int32_t* fire, int32_t* move) {
    Actor* a = (Actor*) actorPtr;
    s32 level = SFModGame_AILevel(a);
    s32 skill;
    s32 personality = 0;
    bool evade;
    SFAIActorOrder order;

    *fire = 0;
    *move = SFAI_MOVE_NONE;
    if (!gSFRun.active || gVersusMode || (level <= 1) || (a->obj.id != OBJ_ACTOR_ALLRANGE)) {
        return false;
    }
    if ((a->aiType == AI360_FOX) || (a->aiType >= AI360_GREAT_FOX)) {
        return false; // missiles, the Great Fox, event handlers
    }
    if (a->aiIndex == AI360_FOX) {
        // chasing Fox
    } else if ((a->aiIndex <= 0) || (a->aiIndex >= SFGAME_ACTORS) || (a->aiIndex == AI360_GREAT_FOX) ||
               (gActors[a->aiIndex].obj.status != OBJ_ACTIVE) ||
               ((gActors[a->aiIndex].obj.id != OBJ_ACTOR_ALLRANGE) &&
                (gActors[a->aiIndex].obj.id != OBJ_ACTOR_TEAM_BOSS)) ||
               (gActors[a->aiIndex].aiType == AI360_MISSILE)) {
        return false; // Sector Z missiles and other special targets keep the original behavior
    }

    if (SFModGame_IsStarWolf(a->aiType)) {
        skill = level;
        evade = true;
        personality = gSFRun.personality[SFModGame_RunCharacter(a->aiType)];
    } else if (SFModGame_IsAlly(a->aiType)) {
        // the team flies as well as Star Wolf, and from level 3 on it dodges
        skill = level;
        evade = level >= 3;
        personality = gSFRun.personality[SFModGame_RunCharacter(a->aiType)];
    } else {
        skill = level;
        evade = (level >= 4) || SFModBoss_IsToughFighter(a);
    }
    SFAI_ActorThink(a, skill, personality, evade, fighting, SFModGame_IsAlly(a->aiType), &order);
    *fire = order.fire ? 1 : 0;
    *move = order.move;

    if (sStoryAIDebug) {
        static s32 sShots;
        static s32 sNearShots; // fired within 6000 of Fox (a fight he can see)
        static s32 sMoves[5];
        static s32 sFrames;
        static s32 sLastFrame;

        sShots += *fire;
        if (*fire && (sqrtf(SQ(a->obj.pos.x - gPlayer[0].pos.x) + SQ(a->obj.pos.z - gPlayer[0].trueZpos)) < 6000.0f)) {
            sNearShots++;
        }
        sMoves[CLAMP(*move, 0, 4)]++;
        if (gGameFrameCount != sLastFrame) {
            sLastFrame = gGameFrameCount;
            if (++sFrames >= 300) {
                printf("[SFGame] story AI (level %d): %d shots (%d near Fox), moves loop %d uturn %d break %d roll %d, Fox "
                       "shields %d\n",
                       level, sShots, sNearShots, sMoves[1], sMoves[2], sMoves[3], sMoves[4], gPlayer[0].shields);
                fflush(stdout);
                sFrames = sShots = sNearShots = 0;
                memset(sMoves, 0, sizeof(sMoves));
            }
        }
    }
    return true;
}

// Strength of the dogfight AI (ActorAllRange) and the personalities of the named pilots
void SFModGame_AdjustAllRange(void* actorPtr, float* fireChance, uint8_t* fireMask, float* fireRange) {
    Actor* a = (Actor*) actorPtr;
    const SFAIPersonality* p = SFModGame_PersonalityOf(a->aiType);
    f32 k = (f32) (SFModGame_AILevel(a) - 1);
    bool enemy = (a->aiType >= AI360_ENEMY) || SFModGame_IsStarWolf(a->aiType);

    if (!gSFRun.active) {
        return;
    }
    // (only this frame's local firing values: the actor's own speed/turn work values persist between frames)
    if (p != NULL) {
        // a personal touch only: difficulty 1 stays close to the original
        *fireChance *= 0.85f + 0.3f * p->aggression;
        *fireRange *= 0.95f + 0.1f * p->aggression;
    }
    if (enemy && (k > 0.0f)) {
        *fireChance *= 1.0f + 0.12f * k;
        *fireRange *= 1.0f + 0.05f * k;
        if (k >= 4.0f) {
            *fireMask &= 3;
        } else if (k >= 2.0f) {
            *fireMask &= 7;
        }
    }
    if (*fireChance > 1.0f) {
        *fireChance = 1.0f;
    }
}

/* ------------------------------------------------------------------------------------------------
 * Game flow: gauntlet, mission practice, red route to Venom
 *
 * Story:    Medium and Hard: Area 6 leads to Venom 1 (instead of straight to Star Wolf); after the boss of
 *           Venom 1 comes the Star Wolf fight of Venom 2 and then the real Andross. Easy as in the original.
 *           Bolse -> Venom 1 -> fake Andross as before.
 * Gauntlet: Corneria, the other planets in a random order, Venom last (Easy: Venom 2 as in the original,
 *           Medium and Hard: the long way). Lives work like in the story (no continues), in Sector Z a
 *           missile that hits the Great Fox costs the try.
 * Practice: one mission, endless tries, the chosen laser and bombs at every try, back to the setup screen
 *           when the mission ends. Z in the pause screen ends a practice mission or the gauntlet.
 * ------------------------------------------------------------------------------------------------ */

typedef struct {
    s32 level;
    const char* name;
    bool redRoute;
} SFPracticeMission;

static const SFPracticeMission sPracticeMissions[] = {
    { LEVEL_CORNERIA, "CORNERIA", false },
    { LEVEL_METEO, "METEO", false },
    { LEVEL_FORTUNA, "FORTUNA", false },
    { LEVEL_KATINA, "KATINA", false },
    { LEVEL_AQUAS, "AQUAS", false },
    { LEVEL_SECTOR_X, "SECTOR X", false },
    { LEVEL_SOLAR, "SOLAR", false },
    { LEVEL_SECTOR_Y, "SECTOR Y", false },
    { LEVEL_ZONESS, "ZONESS", false },
    { LEVEL_TITANIA, "TITANIA", false },
    { LEVEL_MACBETH, "MACBETH", false },
    { LEVEL_SECTOR_Z, "SECTOR Z", false },
    { LEVEL_BOLSE, "BOLSE", false },
    { LEVEL_AREA_6, "AREA 6", false },
    { LEVEL_VENOM_1, "VENOM 1", false },         // Bolse route: Venom 1, fake Andross
    { LEVEL_VENOM_1, "VENOM RED ROUTE", true },  // Area 6 route: Venom 1, Star Wolf, real Andross
    { LEVEL_VENOM_2, "VENOM 2", false },         // the original Area 6 route: Star Wolf, real Andross
};

/* Boss practice: every boss, right before it (endless tries, the practice power-ups). On rails the level starts like
 * from a checkpoint just before the boss in the level's object list (Macbeth: before the train's last part); in
 * All-Range Mode the event timer jumps to just before the boss comes; Bolse and Venom 2 start with theirs, the real
 * Andross skips the maze before him. The Corneria carrier is fought on the sea route (7000 to the right; on the main
 * route it only flies past). */
typedef struct SFPracticeBoss {
    const char* name;
    s32 level;
    s32 phase;
    s32 obj;    // on rails: the boss in the level's object list
    f32 path;   // on rails without one: where to start
    s32 timer;  // All-Range Mode: the event timer
    f32 xRoute; // on rails: the route's sideways offset (Corneria's sea route)
} SFPracticeBoss;

static const SFPracticeBoss sPracticeBosses[] = {
    { "CORNERIA - GRANGA", LEVEL_CORNERIA, 0, OBJ_BOSS_CO_GRANGA, 0.0f, 0 },
    { "CORNERIA - CARRIER", LEVEL_CORNERIA, 0, OBJ_BOSS_CO_CARRIER, 0.0f, 0, 7000.0f },
    { "METEO - CRUSHER", LEVEL_METEO, 0, OBJ_BOSS_ME_CRUSHER, 0.0f, 0 },
    { "FORTUNA - STAR WOLF", LEVEL_FORTUNA, 0, 0, 0.0f, 96 * 30 - 90 },
    { "KATINA - SAUCERER", LEVEL_KATINA, 0, 0, 0.0f, 3800 },
    { "AQUAS - BACOON", LEVEL_AQUAS, 0, OBJ_BOSS_AQ_BACOON, 0.0f, 0 },
    { "SECTOR X - SPYBORG", LEVEL_SECTOR_X, 0, OBJ_BOSS_SX_SPYBORG, 0.0f, 0 },
    { "SOLAR - VULKAIN", LEVEL_SOLAR, 0, OBJ_BOSS_SO_VULKAIN, 0.0f, 0 },
    { "SECTOR Y - SHOGUN", LEVEL_SECTOR_Y, 0, OBJ_BOSS_SY_SHOGUN, 0.0f, 0 },
    { "ZONESS - SARUMARINE", LEVEL_ZONESS, 0, OBJ_BOSS_ZO_SARUMARINE, 0.0f, 0 },
    { "TITANIA - GORAS", LEVEL_TITANIA, 0, OBJ_BOSS_TI_GORAS, 0.0f, 0 },
    { "MACBETH - TRAIN", LEVEL_MACBETH, 0, 0, 98000.0f, 0 },
    { "BOLSE - BASE", LEVEL_BOLSE, 0, 0, 0.0f, 0 },
    { "AREA 6 - GORGON", LEVEL_AREA_6, 0, OBJ_BOSS_A6_GORGON, 0.0f, 0 },
    { "VENOM 1 - GOLEMECH", LEVEL_VENOM_1, 0, OBJ_BOSS_VE1_GOLEMECH, 0.0f, 0 },
    { "VENOM 1 - ANDROSS", LEVEL_VENOM_ANDROSS, 0, OBJ_BOSS_AND_ANDROSS, 0.0f, 0 },
    { "VENOM 2 - STAR WOLF", LEVEL_VENOM_2, 0, 0, 0.0f, 0 },
    { "VENOM 2 - ANDROSS", LEVEL_VENOM_ANDROSS, 1, 0, 0.0f, 0 },
};

static const SFPracticeBoss* SFModGame_Boss(void) {
    return &sPracticeBosses[CLAMP(gSFRun.practiceBoss, 0, ARRAY_COUNT(sPracticeBosses) - 1)];
}

static bool SFModGame_BossPractice(void) {
    return gSFRun.active && !gVersusMode && (gSFRun.mode == SFGAME_PRACTICE) && gSFRun.bossPractice;
}

// Corneria's event actors 1045, 1049 and 1050 only set the ground (grass, rock, water): the last one on the route
static s32 SFModGame_BossGround(ObjectInit* list, s32 end, f32 xRoute) {
    s32 surface = SURFACE_WATER; // Corneria starts over the sea
    s32 i;

    for (i = 0; (i < end) && (list[i].id > OBJ_INVALID); i++) {
        if (fabsf(list[i].xPos - xRoute) >= 4000.0f) {
            continue;
        }
        switch (list[i].id) {
            case ACTOR_EVENT_ID + 45:
                surface = SURFACE_GRASS;
                break;
            case ACTOR_EVENT_ID + 49:
                surface = SURFACE_ROCK;
                break;
            case ACTOR_EVENT_ID + 50:
                surface = SURFACE_WATER;
                break;
        }
    }
    return surface;
}

void SFModGame_BossPracticeJump(void) {
    const SFPracticeBoss* boss;
    ObjectInit* list;
    Player* player = &gPlayer[0];
    s32 i;

    if (!SFModGame_BossPractice() || (gLevelMode != LEVELMODE_ON_RAILS)) {
        return;
    }
    boss = SFModGame_Boss();
    if ((boss->level != gCurrentLevel) || (gLevelPhase != boss->phase)) {
        return;
    }
    // every try: on the boss's route (the object loader and the carrier go by it)
    player->xPath = player->xPathTarget = player->pos.x = boss->xRoute;
    if ((gSavedObjectLoadIndex != 0) || (gSavedPathProgress != 0.0f)) {
        return; // a try after a death goes on from this "checkpoint"
    }
    list = SEGMENTED_TO_VIRTUAL(gLevelObjectInits[gCurrentLevel]);
    if (list == NULL) {
        return;
    }
    if (boss->path > 0.0f) {
        gSavedPathProgress = boss->path;
    } else if (boss->obj != 0) {
        for (i = 0; (i < 10000) && (list[i].id > OBJ_INVALID); i++) {
            if ((list[i].id == boss->obj) && (fabsf(list[i].xPos - boss->xRoute) < 4000.0f)) {
                gSavedPathProgress = MAX(list[i].zPos1 - 1500.0f, 0.0f);
                break;
            }
        }
    }
    if (gSavedPathProgress == 0.0f) {
        return;
    }
    // the first object not behind the start (the loader stops at an object behind the path)
    gSavedObjectLoadIndex = 1;
    while ((list[gSavedObjectLoadIndex].id > OBJ_INVALID) && (list[gSavedObjectLoadIndex].zPos1 < gSavedPathProgress)) {
        gSavedObjectLoadIndex++;
    }
    if (gCurrentLevel == LEVEL_CORNERIA) {
        gSavedGroundSurface = SFModGame_BossGround(list, gSavedObjectLoadIndex, boss->xRoute);
    }
    printf("[SFGame] boss practice: %s, path %.0f, object %d, route %.0f, ground %d\n", boss->name, gSavedPathProgress,
           gSavedObjectLoadIndex, boss->xRoute, gSavedGroundSurface);
    fflush(stdout);
}

// Macbeth: a restart places the train for the checkpoint, far behind Fox here; the locomotive goes 4000 ahead of him
// at his speed, where it would run (the cars past those still coupled fall back as usual)
extern f32 sMaTrainSpeedTarget;

static void SFModGame_BossTrain(void) {
    Actor* loco = NULL;
    f32 dz;
    s32 i;

    for (i = 0; i < ARRAY_COUNT(gActors); i++) {
        if ((gActors[i].obj.status != OBJ_FREE) && (gActors[i].obj.id == OBJ_ACTOR_MA_LOCOMOTIVE)) {
            loco = &gActors[i];
            break;
        }
    }
    if (loco == NULL) {
        return;
    }
    dz = (gPlayer[0].trueZpos - 4000.0f) - loco->obj.pos.z;
    for (i = 0; i < ARRAY_COUNT(gActors); i++) {
        if ((gActors[i].obj.status != OBJ_FREE) && (gActors[i].obj.id >= OBJ_ACTOR_MA_LOCOMOTIVE) &&
            (gActors[i].obj.id <= OBJ_ACTOR_MA_TRAIN_CAR_7)) {
            gActors[i].obj.pos.z += dz;
        }
    }
    sMaTrainSpeedTarget = -15.0f;
    printf("[SFGame] boss practice: the train moved by %.0f\n", dz);
    fflush(stdout);
}

// All-Range Mode: the event timer jumps to just before the boss once Fox is under way; the real Andross: like
// reaching the end of the maze (the fight then goes on rails)

static void SFModGame_BossPracticeUpdate(void) {
    const SFPracticeBoss* boss;

    if (!SFModGame_BossPractice() || sBossTimerDone || (gPlayer[0].state != PLAYERSTATE_ACTIVE)) {
        return;
    }
    sBossTimerDone = true;
    boss = SFModGame_Boss();
    if ((boss->level != gCurrentLevel) || (boss->phase != gLevelPhase)) {
        return;
    }
    if (gCurrentLevel == LEVEL_MACBETH) {
        SFModGame_BossTrain();
    } else if (gLevelMode != LEVELMODE_ALL_RANGE) {
        return;
    } else if (gCurrentLevel == LEVEL_VENOM_ANDROSS) {
        gStartAndrossFightTimer = 1;
        printf("[SFGame] boss practice: %s, past the maze\n", boss->name);
        fflush(stdout);
    } else if ((boss->timer > 0) && (gAllRangeEventTimer < boss->timer)) {
        gAllRangeEventTimer = boss->timer;
        printf("[SFGame] boss practice: %s, event timer %d\n", boss->name, gAllRangeEventTimer);
        fflush(stdout);
    }
}

int32_t SFModGame_PracticeMissionCount(void) {
    return ARRAY_COUNT(sPracticeMissions);
}

int32_t SFModGame_PracticeLevel(int32_t index) {
    return sPracticeMissions[CLAMP(index, 0, ARRAY_COUNT(sPracticeMissions) - 1)].level;
}

static const char* SFModGame_LevelName(s32 level) {
    s32 i;

    if ((level == LEVEL_VENOM_2) || (level == LEVEL_VENOM_ANDROSS)) {
        return "VENOM";
    }
    for (i = 0; i < ARRAY_COUNT(sPracticeMissions); i++) {
        if (sPracticeMissions[i].level == level) {
            return (level == LEVEL_VENOM_1) ? "VENOM" : sPracticeMissions[i].name;
        }
    }
    return "";
}

static bool sPracticeApplied = false;
static bool sSectorZLost = false;
// red route: Venom 1 and the Star Wolf fight are one mission, like Venom 1 and Andross on the Bolse route
static bool sRedCarry = false;
static s32 sCarry[7]; // shields + 1, gold rings, hits, wing states, wing health
static char sResultTitle[48];
static char sResultText[64];

static void SFModGame_ClearResult(void) {
    sResultTitle[0] = '\0';
    sResultText[0] = '\0';
}

static void SFModGame_GauntletResult(const char* what) {
    s32 stage = CLAMP(gSFRun.gauntletIndex, 0, gSFRun.gauntletCount - 1);

    snprintf(sResultTitle, sizeof(sResultTitle), "%s", what);
    snprintf(sResultText, sizeof(sResultText), "STAGE %d OF %d  %s   %d HITS", stage + 1, gSFRun.gauntletCount,
             SFModGame_LevelName(gSFRun.gauntlet[stage]), gTotalHits);
    printf("[SFGame] %s: %s\n", sResultTitle, sResultText);
    fflush(stdout);
}

int32_t SFModGame_FirstLevel(void) {
    if (gSFRun.mode == SFGAME_GAUNTLET) {
        s32 stage = CLAMP(gSFRun.gauntletIndex, 0, gSFRun.gauntletCount - 1);

        gSFRun.redRoute = (gSFRun.gauntlet[stage] == LEVEL_VENOM_1);
        return gSFRun.gauntlet[stage];
    }
    if (gSFRun.bossPractice) {
        gSFRun.redRoute = false;
        return SFModGame_Boss()->level;
    }
    gSFRun.redRoute = sPracticeMissions[CLAMP(gSFRun.practiceMission, 0, ARRAY_COUNT(sPracticeMissions) - 1)].redRoute;
    return SFModGame_PracticeLevel(gSFRun.practiceMission);
}

bool SFModGame_TakeReturnToSetup(void) {
    bool r = sReturnToSetup;

    sReturnToSetup = false;
    return r;
}

static void SFModGame_ToMenu(void) {
    SEQCMD_STOP_SEQUENCE(SEQ_PLAYER_BGM, 1);
    SEQCMD_STOP_SEQUENCE(SEQ_PLAYER_FANFARE, 1);
    gNextGameState = GSTATE_MENU;
    gOptionMenuStatus = OPTION_WAIT;
    gDrawMode = DRAW_NONE;
    gLastGameState = GSTATE_PLAY;
    gStarCount = 0;
    gCamCount = 1;
    gFillScreenAlphaTarget = 0;
    sReturnToSetup = true;
}

static void SFModGame_GoToLevel(s32 level) {
    gNextGameState = GSTATE_PLAY;
    gNextLevel = level;
    gNextLevelPhase = 0;
    gSavedObjectLoadIndex = 0;
    gSavedPathProgress = 0.0f;
    gSavedHitCount = 0;
    gHitCount = 0;
    D_ctx_8017782C = true;
}

// what the map does after a mission (the gauntlet goes straight to the next planet)
static void SFModGame_SaveMissionResult(void) {
    s32 i;

    for (i = 0; i < TEAM_ID_MAX; i++) {
        gPrevPlanetTeamShields[i] = gTeamShields[i];
        gPrevPlanetSavedTeamShields[i] = gSavedTeamShields[i];
        gSavedTeamShields[i] = gTeamShields[i];
    }
    for (i = TEAM_ID_FALCO; i <= TEAM_ID_PEPPY; i++) {
        if (gPrevPlanetTeamShields[i] == 0) {
            gPrevPlanetTeamShields[i] = 255;
        }
    }
    gSavedGoldRingCount[0] = gGoldRingCount[0];
}

/* ---------------------------------------------------------------------------------------------
 * Sound when a level starts through Game_SetGameState (mission practice, gauntlet, red route)
 *
 * The map sets the audio of a level (sound banks, music) before it starts the level itself.
 * Levels the mod starts go through Game_SetGameState instead, which fades every sequence player
 * (music, sound effects, voices) out. The original game only does that on its way into the Venom
 * levels, whose new audio spec (Play_InitLevel) brings the sound back. So: the level's audio spec
 * when the level is set up, and the volumes back in any case (the same spec brings nothing back).
 * --------------------------------------------------------------------------------------------- */

// fox_map.c: the audio spec of a level (the map sets it right before a level starts)
extern void Map_LevelStart_AudioSpecSetup(LevelId level);
// audio_general.c: music volume of the sound options
extern void Audio_RestoreVolumeSettings(u8 audioType);

static bool sLevelAudioPending = false;
static bool sMenuAudioPending = false;

void SFModGame_OnSoundsFadedOut(void) {
    sLevelAudioPending = (gGameState == GSTATE_PLAY) && !gVersusMode;
    // the main menu sets the audio spec of the menus, which brings nothing back when it is already set: after the
    // ranking and the invoice at the end of a playthrough (or after a game over) the game restarts, and without the
    // title screen (its own audio spec) it goes straight back into the menu
    sMenuAudioPending = (gGameState == GSTATE_MENU);
}

static void SFModGame_MenuAudioSetup(void) {
    if (!sMenuAudioPending) {
        return;
    }
    sMenuAudioPending = false;
    SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_SFX, 0, 127);
    SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_VOICE, 0, 127);
    Audio_RestoreVolumeSettings(AUDIO_TYPE_MUSIC);
    printf("[SFGame] menu: audio volumes restored\n");
    fflush(stdout);
}

void SFModGame_LevelAudioSetup(void) {
    if (!sLevelAudioPending) {
        return;
    }
    sLevelAudioPending = false;
    // nothing for Venom, Andross and the training: Play_InitLevel sets theirs
    Map_LevelStart_AudioSpecSetup(gCurrentLevel);
    SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_SFX, 0, 127);
    SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_VOICE, 0, 127);
    Audio_RestoreVolumeSettings(AUDIO_TYPE_MUSIC);
    printf("[SFGame] level %d: audio set up\n", gCurrentLevel);
    fflush(stdout);
}

void SFModGame_OnNextGameState(void) {
    bool levelChange;

    if (!gSFRun.active || gVersusMode) {
        return;
    }
    levelChange = (gNextGameState == GSTATE_PLAY) && (gGameState == GSTATE_PLAY) && (gNextLevel != gCurrentLevel);

    // Venom via Area 6 on Medium and Hard: Venom 1 (with its boss) first ...
    if (levelChange && (gCurrentLevel == LEVEL_AREA_6) && (gNextLevel == LEVEL_VENOM_2) &&
        (gSFRun.mode == SFGAME_STORY) && (gSFRun.difficulty >= SFDIFF_MEDIUM)) {
        gNextLevel = LEVEL_VENOM_1;
        gNextLevelPhase = 0;
        gSFRun.redRoute = true;
        printf("[SFGame] red route: Area 6 -> Venom 1\n");
    }
    if (levelChange && (gCurrentLevel == LEVEL_BOLSE) && (gNextLevel == LEVEL_VENOM_1) && (gSFRun.mode == SFGAME_STORY)) {
        gSFRun.redRoute = false;
    }
    // ... then Star Wolf (Venom 2), which leads to the real Andross
    if (levelChange && gSFRun.redRoute && (gCurrentLevel == LEVEL_VENOM_1) && (gNextLevel == LEVEL_VENOM_2) &&
        (gNextLevelPhase == 2)) {
        gNextLevelPhase = 0;
        gBgColor = 0;
        // what Venom 1 handed on (see Venom1_80198414): used when the Star Wolf fight starts
        sCarry[0] = D_ctx_80177C9C;
        sCarry[1] = D_ctx_80177C94;
        sCarry[2] = D_ctx_80177CA4;
        sCarry[3] = D_ctx_80177CAC;
        sCarry[4] = D_ctx_80177CB4;
        sCarry[5] = D_ctx_80177CBC;
        sCarry[6] = D_ctx_80177CC4;
        sRedCarry = true;
        printf("[SFGame] red route: Venom 1 -> Star Wolf\n");
    }

    switch (gSFRun.mode) {
        case SFGAME_PRACTICE:
            // one mission: back to the setup screen when it ends (the Venom missions end after Andross)
            if ((gNextGameState == GSTATE_MAP) || (gNextGameState == GSTATE_ENDING) ||
                (gNextGameState == GSTATE_GAME_OVER) ||
                (levelChange && (gNextLevel != LEVEL_VENOM_ANDROSS) &&
                 !((gCurrentLevel == LEVEL_VENOM_1) && (gNextLevel == LEVEL_VENOM_2))) ||
                (levelChange && gSFRun.bossPractice)) {
                SFModGame_ClearResult();
                if ((gNextGameState != GSTATE_GAME_OVER) && (gGameState == GSTATE_PLAY)) {
                    if (gSFRun.bossPractice) {
                        snprintf(sResultTitle, sizeof(sResultTitle), "BOSS DEFEATED");
                        snprintf(sResultText, sizeof(sResultText), "%s", SFModGame_Boss()->name);
                    } else {
                        snprintf(sResultTitle, sizeof(sResultTitle), "MISSION COMPLETE");
                        snprintf(sResultText, sizeof(sResultText), "%s   %d HITS",
                                 SFModGame_LevelName(gCurrentLevel), gHitCount);
                    }
                }
                printf("[SFGame] practice mission over\n");
                SFModGame_ToMenu();
            }
            break;

        case SFGAME_GAUNTLET: {
            bool lastStage = gSFRun.gauntletIndex >= gSFRun.gauntletCount - 1;
            bool stageDone = (gNextGameState == GSTATE_MAP) && (gGameState == GSTATE_PLAY);

            if ((gGameState == GSTATE_GAME_OVER) && (gNextGameState == GSTATE_MAP)) {
                // like the story: game over ends the gauntlet (instead of the map, the setup screen shows the result)
                SFModGame_GauntletResult("GAUNTLET OVER");
                SFModGame_ToMenu();
                break;
            }
            // Bolse and Area 6 lead straight to Venom: in the gauntlet that is a finished stage
            if (levelChange && !lastStage && ((gCurrentLevel == LEVEL_BOLSE) || (gCurrentLevel == LEVEL_AREA_6))) {
                stageDone = true;
            } else if (stageDone) {
                SFModGame_SaveMissionResult();
            }
            if (stageDone) {
                if (lastStage) {
                    SFModGame_GauntletResult("GAUNTLET COMPLETE");
                    SFModGame_ToMenu();
                    break;
                }
                gSFRun.gauntletIndex++;
                SFModGame_GoToLevel(gSFRun.gauntlet[gSFRun.gauntletIndex]);
                gSFRun.redRoute = (gSFRun.gauntlet[gSFRun.gauntletIndex] == LEVEL_VENOM_1);
                // the mission tables of the story have room for 7 missions
                gMissionNumber = MIN(gMissionNumber, 5);
                printf("[SFGame] gauntlet stage %d/%d: level %d\n", gSFRun.gauntletIndex + 1, gSFRun.gauntletCount,
                       gNextLevel);
            }
            break;
        }

        default:
            break;
    }
    fflush(stdout);
}

// mission practice and gauntlet rules while playing
static void SFModGame_UpdateRules(void) {
    Player* pl = &gPlayer[0];

    if ((pl->state == PLAYERSTATE_INIT) || (pl->state == PLAYERSTATE_DOWN) || (pl->state == PLAYERSTATE_NEXT)) {
        sPracticeApplied = false;
    }
    // red route: shields, wings, gold rings and hits of Venom 1 go on into the Star Wolf fight
    if (sRedCarry && ((pl->state == PLAYERSTATE_LEVEL_INTRO) || (pl->state == PLAYERSTATE_ACTIVE))) {
        sRedCarry = false;
        if ((gCurrentLevel == LEVEL_VENOM_2) && (gLevelPhase == 0) && (sCarry[0] != 0)) {
            pl->shields = sCarry[0] - 1;
            gGoldRingCount[0] = gSavedGoldRingCount[0] = sCarry[1];
            gHitCount = gSavedHitCount = sCarry[2];
            pl->arwing.rightWingState = sCarry[3];
            pl->arwing.leftWingState = sCarry[4];
            gRightWingHealth[0] = sCarry[5];
            gLeftWingHealth[0] = sCarry[6];
            printf("[SFGame] red route: carried over shields %d, hits %d\n", pl->shields, gHitCount);
            fflush(stdout);
        }
    }
    if (gSFRun.mode == SFGAME_PRACTICE) {
        static const s32 sLasers[] = { LASERS_SINGLE, LASERS_TWIN, LASERS_HYPER };

        // endless tries
        if (gLifeCount[0] < 2) {
            gLifeCount[0] = 2;
        }
        // the chosen upgrades at every try
        if (!sPracticeApplied && ((pl->state == PLAYERSTATE_LEVEL_INTRO) || (pl->state == PLAYERSTATE_ACTIVE))) {
            sPracticeApplied = true;
            gLaserStrength[0] = sLasers[CLAMP(gSFRun.practiceLaser, 0, 2)];
            gBombCount[0] = gSFRun.practiceBombs;
        }
    }
    // gauntlet: in Sector Z every missile has to be stopped
    if (gGreatFoxIntact) {
        sSectorZLost = false;
    } else if ((gSFRun.mode == SFGAME_GAUNTLET) && (gCurrentLevel == LEVEL_SECTOR_Z) && !sSectorZLost &&
               (pl->state == PLAYERSTATE_ACTIVE)) {
        sSectorZLost = true;
        pl->shields = 0;
        Player_ApplyDamage(pl, 0, 10);
        printf("[SFGame] gauntlet: a missile hit the Great Fox - this try is lost\n");
        fflush(stdout);
    }
}

void SFModGame_PauseUpdate(void) {
    if (!gSFRun.active || gVersusMode || (gSFRun.mode == SFGAME_STORY)) {
        return;
    }
    if (gControllerPress[gMainController].button & Z_TRIG) {
        Audio_PlayPauseSfx(0);
        Audio_StopPlayerNoise(0);
        Audio_KillSfxBySource(gPlayer[0].sfxSource);
        gPlayState = PLAY_UPDATE;
        SFModGame_ClearResult();
        if (gSFRun.mode == SFGAME_GAUNTLET) {
            SFModGame_GauntletResult("GAUNTLET ENDED");
        }
        printf("[SFGame] quit from the pause screen\n");
        fflush(stdout);
        SFModGame_ToMenu();
    }
}

static void SFModGame_HudText(s32 y, f32 scale, const char* text) {
    s32 width = (s32) (Graphics_GetSmallTextWidth((char*) text) * scale);

    Graphics_DisplaySmallText((SCREEN_WIDTH - width) / 2, y, scale, scale, (char*) text);
}

void SFModGame_DrawHud(void) {
    char text[48];
    bool paused;

    if (!gSFRun.active || gVersusMode || (gGameState != GSTATE_PLAY) || (gSFRun.mode == SFGAME_STORY)) {
        return;
    }
    paused = (gPlayState == PLAY_PAUSE);
    if (!paused && (gLevelStartStatusScreenTimer == 0)) {
        return;
    }
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    RCP_SetupDL(&gMasterDisp, SETUPDL_83);
    gDPSetPrimColor(gMasterDisp++, 0, 0, 255, 255, 0, 255);
    if (gSFRun.mode == SFGAME_GAUNTLET) {
        snprintf(text, sizeof(text), "GAUNTLET  STAGE %d OF %d", gSFRun.gauntletIndex + 1, gSFRun.gauntletCount);
    } else {
        snprintf(text, sizeof(text), gSFRun.bossPractice ? "BOSS PRACTICE" : "MISSION PRACTICE");
    }
    SFModGame_HudText(36, 1.0f, text);
    if (paused) {
        gDPSetPrimColor(gMasterDisp++, 0, 0, 200, 200, 200, 255);
        SFModGame_HudText(226, 0.85f, (gSFRun.mode == SFGAME_GAUNTLET) ? "Z  END THE GAUNTLET" : "Z  END PRACTICE");
    }
    gDPSetTextureFilter(gMasterDisp++, G_TF_BILERP);
}

/* ------------------------------------------------------------------------------------------------
 * Setup screen of the "Main Game" card
 * ------------------------------------------------------------------------------------------------ */

typedef enum {
    GROW_MODE,
    GROW_DIFFICULTY,
    GROW_EXPERT,
    GROW_MISSION,
    GROW_LASER,
    GROW_BOMBS,
    GROW_START,
    GROW_COUNT
} SFGameMenuRow;

static bool sMenuOpen = false;
static s32 sMenuRow;
static s32 sRepeatDir;
static s32 sRepeatTimer;
static s32 sRepeatDirX;
static s32 sRepeatTimerX;
static s32 sStarting;

static bool SFModGame_RowVisible(s32 row) {
    if ((row == GROW_MISSION) || (row == GROW_LASER) || (row == GROW_BOMBS)) {
        return gSFRun.mode == SFGAME_PRACTICE;
    }
    return true;
}

static s32 SFModGame_Axis(s32 stick, u16 buttons, u16 neg, u16 pos, s32* dir, s32* timer) {
    s32 d = 0;

    if ((stick < -30) || (buttons & neg)) {
        d = -1;
    } else if ((stick > 30) || (buttons & pos)) {
        d = 1;
    }
    if (d == 0) {
        *dir = 0;
        return 0;
    }
    if (d != *dir) {
        *dir = d;
        *timer = 12;
        return d;
    }
    if (--(*timer) <= 0) {
        *timer = 4;
        return d;
    }
    return 0;
}

static s32 SFModGame_Wrap(s32 v, s32 lo, s32 hi) {
    return (v < lo) ? hi : ((v > hi) ? lo : v);
}

static void SFModGame_Change(s32 dir) {
    switch (sMenuRow) {
        case GROW_MODE: {
            // story, gauntlet, mission practice, boss practice (a practice)
            s32 idx = SFModGame_Wrap((gSFRun.bossPractice ? 3 : gSFRun.mode) + dir, 0, 3);

            gSFRun.bossPractice = (idx == 3);
            gSFRun.mode = gSFRun.bossPractice ? SFGAME_PRACTICE : idx;
            break;
        }
        case GROW_DIFFICULTY:
            gSFRun.difficulty = SFModGame_Wrap(gSFRun.difficulty + dir, SFDIFF_EASY, SFDIFF_HARD);
            break;
        case GROW_EXPERT:
            gSFRun.expert = !gSFRun.expert;
            break;
        case GROW_MISSION:
            if (gSFRun.bossPractice) {
                gSFRun.practiceBoss = SFModGame_Wrap(gSFRun.practiceBoss + dir, 0, ARRAY_COUNT(sPracticeBosses) - 1);
                break;
            }
            gSFRun.practiceMission = SFModGame_Wrap(gSFRun.practiceMission + dir, 0, SFModGame_PracticeMissionCount() - 1);
            break;
        case GROW_LASER:
            gSFRun.practiceLaser = SFModGame_Wrap(gSFRun.practiceLaser + dir, 0, 2);
            break;
        case GROW_BOMBS:
            gSFRun.practiceBombs = SFModGame_Wrap(gSFRun.practiceBombs + dir, 0, 9);
            break;
    }
}

static void SFModGame_LoadSettings(void) {
    gSFRun.mode = CLAMP(CVarGetInteger(CVAR_SFGAME_PREFIX "Mode", SFGAME_STORY), 0, SFGAME_MODE_COUNT - 1);
    // (the old setting "Difficulty" had the levels 1-7)
    gSFRun.difficulty = CLAMP(CVarGetInteger(CVAR_SFGAME_PREFIX "Level", SFDIFF_EASY), SFDIFF_EASY, SFDIFF_HARD);
    gSFRun.bossPractice = (CVarGetInteger(CVAR_SFGAME_PREFIX "BossPractice", 0) != 0) && (gSFRun.mode == SFGAME_PRACTICE);
    gSFRun.practiceBoss = CLAMP(CVarGetInteger(CVAR_SFGAME_PREFIX "PracticeBoss", 0), 0, ARRAY_COUNT(sPracticeBosses) - 1);
    gSFRun.practiceMission = CLAMP(CVarGetInteger(CVAR_SFGAME_PREFIX "PracticeMission", 0), 0,
                                   SFModGame_PracticeMissionCount() - 1);
    gSFRun.practiceLaser = CLAMP(CVarGetInteger(CVAR_SFGAME_PREFIX "PracticeLaser", 0), 0, 2);
    gSFRun.practiceBombs = CLAMP(CVarGetInteger(CVAR_SFGAME_PREFIX "PracticeBombs", 3), 0, 9);
    gSFRun.expert = false; // never remembered: expert mode is off unless chosen again
}

static void SFModGame_SaveSettings(void) {
    CVarSetInteger(CVAR_SFGAME_PREFIX "Mode", gSFRun.mode);
    CVarSetInteger(CVAR_SFGAME_PREFIX "Level", gSFRun.difficulty);
    CVarSetInteger(CVAR_SFGAME_PREFIX "PracticeMission", gSFRun.practiceMission);
    CVarSetInteger(CVAR_SFGAME_PREFIX "BossPractice", gSFRun.bossPractice ? 1 : 0);
    CVarSetInteger(CVAR_SFGAME_PREFIX "PracticeBoss", gSFRun.practiceBoss);
    CVarSetInteger(CVAR_SFGAME_PREFIX "PracticeLaser", gSFRun.practiceLaser);
    CVarSetInteger(CVAR_SFGAME_PREFIX "PracticeBombs", gSFRun.practiceBombs);
    CVarSave();
}

static void SFModGame_Start(void) {
    SFModGame_SaveSettings();
    SFModGame_ClearResult();
    SFModGame_NewPlaythrough();
    gExpertMode = gSFRun.expert;
    sMenuOpen = false;
    if (gSFRun.mode == SFGAME_STORY) {
        Option_SFMod_StartMainGame();
    } else {
        Option_SFMod_StartLevel(SFModGame_FirstLevel());
        if ((gSFRun.mode == SFGAME_PRACTICE) && gSFRun.bossPractice) {
            gNextLevelPhase = SFModGame_Boss()->phase; // Andross: 0 Venom 1's, 1 the real one (Venom 2)
        }
    }
}

void SFModGame_MenuUpdate(void) {
    OSContPad* hold = &gControllerHold[gMainController];
    OSContPad* press = &gControllerPress[gMainController];
    s32 dy;
    s32 dx;

    if (!sMenuOpen) {
        SFModGame_LoadSettings();
        sMenuOpen = true;
        sMenuRow = GROW_START;
        sStarting = 0;
        sRepeatDir = sRepeatDirX = 0;
        gStarCount = 800;
        gBlurAlpha = 255;
        return;
    }
    if (sStarting > 0) {
        if (--sStarting == 0) {
            SFModGame_Start();
        }
        return;
    }

    dy = SFModGame_Axis(-press->stick_y, hold->button, U_JPAD, D_JPAD, &sRepeatDir, &sRepeatTimer);
    dx = SFModGame_Axis(press->stick_x, hold->button, L_JPAD, R_JPAD, &sRepeatDirX, &sRepeatTimerX);
    if (dy != 0) {
        do {
            sMenuRow = SFModGame_Wrap(sMenuRow + dy, 0, GROW_COUNT - 1);
        } while (!SFModGame_RowVisible(sMenuRow));
        AUDIO_PLAY_SFX(NA_SE_CURSOR, gDefaultSfxSource, 4);
    }
    if ((dx != 0) && (sMenuRow != GROW_START)) {
        SFModGame_Change(dx);
        AUDIO_PLAY_SFX(NA_SE_ARWING_CURSOR, gDefaultSfxSource, 4);
    }
    if ((press->button & A_BUTTON) && (sMenuRow != GROW_START)) {
        SFModGame_Change(1);
        AUDIO_PLAY_SFX(NA_SE_ARWING_CURSOR, gDefaultSfxSource, 4);
    } else if (press->button & (START_BUTTON | A_BUTTON)) {
        AUDIO_PLAY_SFX(NA_SE_ARWING_DECIDE, gDefaultSfxSource, 4);
        sStarting = 12;
        return;
    }
    if (press->button & B_BUTTON) {
        SFModGame_SaveSettings();
        SFModGame_ClearResult();
        sMenuOpen = false;
        Option_SFMod_ReturnToMainMenu();
    }
}

static void SFModGame_TextColor(u8 r, u8 g, u8 b) {
    RCP_SetupDL(&gMasterDisp, SETUPDL_83);
    gDPSetPrimColor(gMasterDisp++, 0, 0, r, g, b, 255);
}

static void SFModGame_TextCentered(s32 y, f32 scale, const char* text) {
    s32 width = (s32) (Graphics_GetSmallTextWidth((char*) text) * scale);

    Graphics_DisplaySmallText((SCREEN_WIDTH - width) / 2, y, scale, scale, (char*) text);
}

void SFModGame_MenuDraw(void) {
    static const char* sLaserNames[] = { "SINGLE", "TWIN", "HYPER" };
    static const char* sModeHelp[SFGAME_MODE_COUNT + 1] = {
        "THE NORMAL GAME",
        "ALL PLANETS IN A RANDOM ORDER",
        "ANY MISSION - ENDLESS TRIES",
        "ANY BOSS - RIGHT BEFORE IT - ENDLESS TRIES",
    };
    char text[48];
    s32 row;
    s32 y = 60;
    const s32 labelX = 56;
    const s32 valueX = 168;
    s32 width;

    if (!sMenuOpen) {
        return;
    }
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);

    SFModGame_TextColor(255, 255, 255);
    width = Graphics_GetLargeTextWidth("MAIN GAME");
    Graphics_DisplayLargeText((SCREEN_WIDTH - width) / 2, 16, 1.0f, 1.0f, "MAIN GAME");

    // result of the gauntlet or practice mission that just ended
    if (sResultTitle[0] != '\0') {
        SFModGame_TextColor(255, 200, 60);
        SFModGame_TextCentered(36, 0.85f, sResultTitle);
        SFModGame_TextColor(220, 220, 220);
        SFModGame_TextCentered(46, 0.85f, sResultText);
    }

    for (row = 0; row < GROW_COUNT; row++) {
        const char* label = "";
        bool selected = (row == sMenuRow);

        if (!SFModGame_RowVisible(row)) {
            continue;
        }
        text[0] = '\0';
        switch (row) {
            case GROW_MODE:
                label = "MODE";
                snprintf(text, sizeof(text), "%s", gSFRun.bossPractice ? "BOSS PRACTICE" : sModeNames[gSFRun.mode]);
                break;
            case GROW_DIFFICULTY:
                label = "DIFFICULTY";
                snprintf(text, sizeof(text), "%s", SFModGame_DifficultyName(gSFRun.difficulty));
                break;
            case GROW_EXPERT:
                label = "EXPERT MODE";
                snprintf(text, sizeof(text), "%s", gSFRun.expert ? "ON" : "OFF");
                break;
            case GROW_MISSION:
                if (gSFRun.bossPractice) {
                    label = "BOSS";
                    snprintf(text, sizeof(text), "%s", SFModGame_Boss()->name);
                    break;
                }
                label = "MISSION";
                snprintf(text, sizeof(text), "%s", sPracticeMissions[gSFRun.practiceMission].name);
                break;
            case GROW_LASER:
                label = "LASER";
                snprintf(text, sizeof(text), "%s", sLaserNames[gSFRun.practiceLaser]);
                break;
            case GROW_BOMBS:
                label = "SMART BOMBS";
                snprintf(text, sizeof(text), "%d", gSFRun.practiceBombs);
                break;
            case GROW_START:
                y += 8;
                if (selected) {
                    SFModGame_TextColor(255, 255, 0);
                } else {
                    SFModGame_TextColor(200, 200, 200);
                }
                if (!selected || (gGameFrameCount & 8) || (sStarting > 0)) {
                    SFModGame_TextCentered(y, 1.0f, "START");
                }
                y += 14;
                continue;
        }
        if (selected) {
            SFModGame_TextColor(255, 255, 160);
        } else {
            SFModGame_TextColor(200, 200, 200);
        }
        Graphics_DisplaySmallText(labelX, y, 1.0f, 1.0f, (char*) label);
        if (selected) {
            SFModGame_TextColor(255, 255, 0);
        }
        Graphics_DisplaySmallText(valueX, y, 1.0f, 1.0f, text);
        y += 14;
    }

    SFModGame_TextColor(150, 150, 150);
    SFModGame_TextCentered(y + 10, 0.85f, sModeHelp[gSFRun.bossPractice ? 3 : gSFRun.mode]);
    if (gSFRun.difficulty == SFDIFF_EASY) {
        SFModGame_TextCentered(y + 22, 0.85f, "EASY IS THE ORIGINAL GAME");
    }
    SFModGame_TextCentered(SCREEN_HEIGHT - 22, 0.75f, "UP DOWN SELECT   LEFT RIGHT CHANGE   START BEGIN   B BACK");

    gDPSetTextureFilter(gMasterDisp++, G_TF_BILERP);
}

/* ------------------------------------------------------------------------------------------------
 * Automated testing (environment variables, never set in normal play)
 *   SFMOD_TEST_GAME=<0 story, 1 gauntlet, 2 practice>   start a playthrough right after booting
 *   SFMOD_TEST_DIFFICULTY=<1 easy, 2 medium, 3 hard>  SFMOD_TEST_SEED=<n>  SFMOD_TEST_GAUNTLET_STAGE=<index>
 *   SFMOD_TEST_PRACTICE=<mission index>  SFMOD_TEST_PRACTICE_LASER=<0-2>  SFMOD_TEST_PRACTICE_BOMBS=<n>
 *   SFMOD_TEST_EXPERT=1 expert mode  SFMOD_TEST_BOSS=<boss index> boss practice (with SFMOD_TEST_GAME=2)  SFMOD_TEST_WOLF_MET=<bit mask of levels where Star Wolf was met>
 *   story: SFMOD_TEST_LEVEL=<level id> is the first level (default Corneria), SFMOD_TEST_LEVEL_PHASE=<phase>
 *   (Andross, level 9: 1 is the real one)
 * ------------------------------------------------------------------------------------------------ */

static bool sTestBooted = false;

// the boot initialization clears expert mode after the test boot (it runs before that part)
void SFModGame_AfterBootInit(void) {
    if (sTestBooted) {
        gExpertMode = gSFRun.expert;
    }
}

static s32 SFModGame_EnvInt(const char* name, s32 def, s32 lo, s32 hi) {
    const char* v = getenv(name);

    return (v != NULL) ? CLAMP(atoi(v), lo, hi) : def;
}

bool SFModGame_TestBoot(void) {
    const char* mode = getenv("SFMOD_TEST_GAME");
    s32 level;

    if (mode == NULL) {
        return false;
    }
    gSFRun.mode = CLAMP(atoi(mode), 0, SFGAME_MODE_COUNT - 1);
    gSFRun.difficulty = SFModGame_EnvInt("SFMOD_TEST_DIFFICULTY", SFDIFF_EASY, SFDIFF_EASY, SFDIFF_HARD);
    gSFRun.practiceMission = SFModGame_EnvInt("SFMOD_TEST_PRACTICE", 0, 0, SFModGame_PracticeMissionCount() - 1);
    gSFRun.bossPractice = (gSFRun.mode == SFGAME_PRACTICE) && (getenv("SFMOD_TEST_BOSS") != NULL);
    gSFRun.practiceBoss = SFModGame_EnvInt("SFMOD_TEST_BOSS", 0, 0, ARRAY_COUNT(sPracticeBosses) - 1);
    gSFRun.practiceLaser = SFModGame_EnvInt("SFMOD_TEST_PRACTICE_LASER", 0, 0, 2);
    gSFRun.practiceBombs = SFModGame_EnvInt("SFMOD_TEST_PRACTICE_BOMBS", 3, 0, 9);
    gSFRun.expert = SFModGame_EnvInt("SFMOD_TEST_EXPERT", 0, 0, 1);
    sSeedOverride = (u32) SFModGame_EnvInt("SFMOD_TEST_SEED", 0, 0, 0x7FFFFFFF);
    SFModGame_ClearResult();
    SFModGame_NewPlaythrough();
    sSeedOverride = 0;
    gSFRun.wolfMetLevels = (u32) SFModGame_EnvInt("SFMOD_TEST_WOLF_MET", 0, 0, 0x7FFFFFFF);
    if (gSFRun.mode == SFGAME_GAUNTLET) {
        gSFRun.gauntletIndex = SFModGame_EnvInt("SFMOD_TEST_GAUNTLET_STAGE", 0, 0, gSFRun.gauntletCount - 1);
    }
    if (gSFRun.mode == SFGAME_STORY) {
        level = SFModGame_EnvInt("SFMOD_TEST_LEVEL", LEVEL_CORNERIA, 0, LEVEL_VERSUS);
    } else {
        level = SFModGame_FirstLevel();
    }
    gExpertMode = gSFRun.expert;
    sTestBooted = true;
    gClearPlayerInfo = true;
    gNextLevel = level;
    gNextLevelPhase = (gSFRun.mode == SFGAME_STORY) ? SFModGame_EnvInt("SFMOD_TEST_LEVEL_PHASE", 0, 0, 3) : 0;
    if (gSFRun.bossPractice) {
        gNextLevelPhase = SFModGame_Boss()->phase;
    }
    gNextGameState = GSTATE_PLAY;
    gSavedObjectLoadIndex = 0;
    gSavedPathProgress = 0.0f;
    D_ctx_8017782C = true;
    gHitCount = 0;
    gTotalHits = 0;
    gMissionNumber = 0;
    printf("[SFGame] test boot: %s, level %d, stage %d\n", sModeNames[gSFRun.mode], level, gSFRun.gauntletIndex);
    fflush(stdout);
    return true;
}
