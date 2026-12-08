#pragma once

/*
 * Main game of the mod: the setup screen of the "Main Game" card (mode, difficulty Easy/Medium/Hard, expert
 * mode, mission practice settings), the state of the current playthrough, and the general difficulty effects.
 * The rules of the single bosses and missions are in SFModBoss.c.
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

typedef enum SFGameMode {
    SFGAME_STORY,
    SFGAME_GAUNTLET,
    SFGAME_PRACTICE,
    SFGAME_MODE_COUNT
} SFGameMode;

// characters that get a personality for the whole playthrough
typedef enum SFRunCharacter {
    SFRUN_FALCO,
    SFRUN_SLIPPY,
    SFRUN_PEPPY,
    SFRUN_WOLF,
    SFRUN_LEON,
    SFRUN_PIGMA,
    SFRUN_ANDREW,
    SFRUN_BILL,
    SFRUN_KATT,
    SFRUN_CHARACTER_COUNT
} SFRunCharacter;

typedef enum SFDifficulty {
    SFDIFF_EASY = 1, // the original game
    SFDIFF_MEDIUM,
    SFDIFF_HARD,
} SFDifficulty;

typedef struct SFRunState {
    bool active;          // a playthrough started from the setup screen is running
    int32_t mode;         // SFGameMode
    int32_t difficulty;   // SFDifficulty
    bool expert;
    int32_t practiceMission; // index into the practice mission list
    int32_t practiceLaser;   // 0 single, 1 twin, 2 hyper
    int32_t practiceBombs;
    uint32_t seed;
    int32_t personality[SFRUN_CHARACTER_COUNT];
    // gauntlet
    int32_t gauntlet[16];   // levels in the order they are played
    int32_t gauntletCount;
    int32_t gauntletIndex;
    // Venom via Area 6: Venom 1, then Star Wolf, then the real Andross
    bool redRoute;
    // levels in which Star Wolf was met in this playthrough (bit = level id): their lines depend on it
    uint32_t wolfMetLevels;
    // boss practice (mode SFGAME_PRACTICE): start right before a boss
    bool bossPractice;
    int32_t practiceBoss;
} SFRunState;

extern SFRunState gSFRun;

// difficulty of what is being played right now (SFDIFF_EASY outside of the main game)
int32_t SFModGame_Difficulty(void);
bool SFModGame_Medium(void); // Medium or Hard
bool SFModGame_Hard(void);
const char* SFModGame_DifficultyName(int32_t level);
// AI level 1-7 of an all-range actor (1: the original AI)
int32_t SFModGame_AILevel(void* actor);

// setup screen (the main menu's "Main Game" card)
void SFModGame_MenuUpdate(void);
void SFModGame_MenuDraw(void);
void SFModGame_OnMenuEntered(void);
int32_t SFModGame_PracticeMissionCount(void);
int32_t SFModGame_PracticeLevel(int32_t index);

// game flow (gauntlet, practice, red route): called before the game switches to gNextGameState
void SFModGame_OnNextGameState(void);
bool SFModGame_TakeReturnToSetup(void);
int32_t SFModGame_FirstLevel(void);
// false after a gauntlet or a practice mission: they don't go into the ranking
bool SFModGame_EndedRunIsRanked(void);
// while paused: Z quits a practice mission or the gauntlet
void SFModGame_PauseUpdate(void);
// gauntlet stage / practice texts over the HUD
void SFModGame_DrawHud(void);
// automated testing: SFMOD_TEST_GAME=<mode> (see SFModGame.c)
bool SFModGame_TestBoot(void);
void SFModGame_AfterBootInit(void);

// difficulty effects
uint16_t SFModGame_ScaleBossDamage(uint16_t damage);
uint16_t SFModGame_ScaleActorDamage(void* actor, int32_t sourceId, uint16_t damage);
// Star Wolf: health at the start, below which a hit pilot gives up his target, and for the radio's shield bar
int32_t SFModGame_StarWolfHealth(void);
int32_t SFModGame_StarWolfFleeHealth(void);
float SFModGame_StarWolfShieldBar(int32_t health);
// Star Wolf appears in every mission it can appear in (Hard)
bool SFModGame_StarWolfAlways(void);

// Enemy fire. Object_Update tells which actor updates (-1: none or a boss); the shot functions of fox_effect.c
// report every shot they spawn (the effect they set up and how to fire it again).
void SFModGame_SetShooter(int32_t actorIndex);
void SFModGame_OnShotAimed(void* effect, int32_t objId, float x, float y, float z, float speed, bool atCamera);
void SFModGame_OnShotVel(void* effect, int32_t objId, float x, float y, float z, float xRot, float yRot, float zRot,
                         float unkX, float unkY, float unkZ, float xVel, float yVel, float zVel, float scale2);
void SFModGame_OnShotMtx(void* effect, int32_t objId, void* pos, void* rot, void* arg3, void* arg4, float scale2);
// event actors: the script table (asset path) of the level, called when an actor reads its script
void SFModGame_OnEventScript(void* actor, const char* scriptTable);
// event actors: shooting actions that don't go through the shot functions (blue energy balls, rings)
void SFModGame_OnEventShotAction(void* actor, int32_t action);
// a copy of the shot effect (Hard: twice as many bullets), turned by yawOffset degrees
void SFModGame_DoubleShot(void* effect, float yawOffset);
// turn a shot effect's flight by yaw / pitch degrees
void SFModGame_TurnShot(void* effect, float yaw, float pitch);

void SFModGame_Update(void); // once per game frame while playing
// Game_SetGameState faded all sounds out / Play_InitLevel: the sounds of a level the mod started
void SFModGame_OnSoundsFadedOut(void);
void SFModGame_LevelAudioSetup(void);
void SFModGame_AdjustAllRange(void* actor, float* fireChance, uint8_t* fireMask, float* fireRange);
bool SFModGame_ActorHasTwinLaser(void* actor);
// boss fights: the team stays out of the way (OBJ_ACTOR_TEAM_BOSS, after its action was chosen)
void SFModGame_TeamBossHold(void* actor);
// all-range dogfights: the team and Star Wolf pick whom to fight (Medium and Hard)
void SFModGame_StoryTargets(void* actor);
bool SFModGame_OncePerSomersault(void);
void SFModGame_ManeuverCooldown(void* actor);
// Star Wolf shows up in this level (count the encounter)
void SFModGame_OnStarWolfMet(void);
// Medium/Hard: a power-up that heals Fox heals every teammate who still flies by as much (the three gold rings
// extend their shields too: their most is Fox's)
void SFModGame_HealTeam(int32_t amount);
// a teammate's shields for the 0-255 gauge (extended shields: the part of their most)
int32_t SFModGame_TeamShieldBar(int32_t shields);
// a level (re)starts
void SFModGame_OnInitLevel(void);
// boss practice: a level on rails starts right before its boss (Player_Setup, before the path is set)
void SFModGame_BossPracticeJump(void);
// after a death (story, gauntlet), once the screen is black: true while the player chooses how to go on
bool SFModGame_DeathChoiceWait(void);
// drawn over the black screen
void SFModGame_DrawOverFill(void);
// the line of an intro (who: 0-3 Wolf, Leon, Pigma, Andrew, 4 Fox's answer) for this encounter: the first one in a
// playthrough has Fortuna's lines, the later ones Bolse's (Venom 2 keeps its own); original: the level's line
uint16_t* SFModGame_WolfIntroLine(int32_t who, uint16_t* original);
bool SFModGame_StarWolfCrash(void* actor);
// damage the team takes (Medium and Hard: less, like better pilots)
int32_t SFModGame_ScaleTeamDamage(int32_t damage);
// new AI for a chasing all-range actor: true when it flies this actor (fire 0/1, move SFAIActorMove)
bool SFModGame_StoryAI(void* actor, bool fighting, int32_t* fire, int32_t* move);

#ifdef __cplusplus
}
#endif
