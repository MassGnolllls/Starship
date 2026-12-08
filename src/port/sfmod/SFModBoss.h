#pragma once

/*
 * Medium and Hard: the rules of the single bosses and missions (the spreadsheet "StarFox64_Difficulty_Rework").
 * The general rules (boss health, Star Wolf, enemy fire) are in SFModGame.c.
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

void SFModBoss_NewPlaythrough(void);
void SFModBoss_Update(void); // once per game frame while playing (after the objects)
void SFModBoss_OnNewActor(void* actor);

// actors that are parts of bosses: they take damage like a boss (more health)
bool SFModBoss_ActorIsBossPart(void* actor);
// actors whose shots follow the rules of their boss, not the general "twice as fast" rule
bool SFModBoss_ActorHasOwnFireRules(void* actor);
// the tougher fighters of the missions (Sector Z, Bolse, Venom 2): Star Wolf's stats, black on the radar
bool SFModBoss_IsToughFighter(void* actor);

// the mod's all-range fighters: one of them?, model (true: drawn), radar mark, twin lasers
bool SFModBoss_IsFighter(void* actor);
bool SFModBoss_DrawFighter(void* actor);
bool SFModBoss_FighterHasTwinLaser(void* actor);
// a fight where the mod's fighters may shoot although no all-range event handler runs it (Corneria's Granga)
bool SFModBoss_FightOn(void);
// boss fights: a member of the boss team takes on the mod's fighters (true: it has one)
bool SFModBoss_TeamFightsFighters(void* actor);

// Corneria
int32_t SFModBoss_GrangaMissiles(void); // rockets per arm and attack
void SFModBoss_CarrierUpdate(void* boss, void* hatchPos);

// Meteo
int32_t SFModBoss_MeteoCounterCharge(int32_t base);
void SFModBoss_MeteoCounterFired(void);
bool SFModBoss_MeteoCounterAimed(void* effect);
int32_t SFModBoss_MeteoCooldown(int32_t frames);
int32_t SFModBoss_MeteoDrill(int32_t frames);

// Sector Y
void SFModBoss_ShogunInit(void* boss);
int32_t SFModBoss_ShogunFireTimer(void* boss, int32_t frames);
bool SFModBoss_ShogunHit(void* boss);
bool SFModBoss_UpdateTurret(void* actor);
int32_t SFModBoss_TeamAttackGap(void);
bool SFModBoss_TeamAttacksBoss(void);

// Solar
void SFModBoss_VulkainCooldown(void* boss);
void SFModBoss_VulkainTurn(void* boss, float yaw);
// Sector Z: radar warnings where the next missiles come from (up to 6 points)
int32_t SFModBoss_SzRadarWarnings(void* pos, float* yaw, float range);
void SFModBoss_VulkainFireArcs(float x, float z);

// Macbeth (the boss is OBJ_ACTOR_207; its spears are OBJ_ACTOR_MA_SPEAR)
bool SFModBoss_MacbethAttackNow(int32_t mask);
int32_t SFModBoss_MacbethBombMask(int32_t mask);
int32_t SFModBoss_MacbethBombCount(int32_t count);
int32_t SFModBoss_MacbethSpears(int32_t count);
void SFModBoss_MacbethSpearVolley(void);
void SFModBoss_MacbethSpearSetup(void* spear);
float SFModBoss_MacbethSpearX(void* spear, float x);
float SFModBoss_MacbethSpearZ(void* spear, float z);
float SFModBoss_MacbethSpearRotZ(void* spear, float rotZ);
float SFModBoss_MacbethSpearStickY(void* spear, float y);
bool SFModBoss_MacbethSpearExplode(void* spear);

// Zoness
int32_t SFModBoss_ZonessShots(void);
float SFModBoss_ZonessSpread(int32_t n, float minAngle, float maxAngle);
int32_t SFModBoss_ZonessFirePause(int32_t frames);
bool SFModBoss_ZonessAnchorDue(void* anchor);
float SFModBoss_ZonessAnchorSpeed(float speed);
int32_t SFModBoss_ZonessAnchorFlight(int32_t frames);

// Area 6
int32_t SFModBoss_GorgonTentacles(void);
int32_t SFModBoss_GorgonFighters(int32_t eventType);
void SFModBoss_GorgonBallHit(void);
float SFModBoss_GorgonBallSpeed(float speed);
int32_t SFModBoss_GorgonLaserTime(int32_t frames);
void SFModBoss_GorgonHit(void* boss, bool ballPhase);

// Aquas
int32_t SFModBoss_BacoonPearls(int32_t count);

// Titania
bool SFModBoss_GorasFireFrame(int32_t animFrame, int32_t fireFrame);
int32_t SFModBoss_GorasRegen(int32_t frames);
float SFModBoss_GorasRegenSpeed(float speed);
void SFModBoss_GorasSpin(void* boss);

// Venom 1
void SFModBoss_Ve1StatueInit(void* statue);
void SFModBoss_Ve1PillarInit(void* pillar);

// all-range missions: Fortuna, Bolse (Hard: each enemy the level sends out gets a twin), Katina
void SFModBoss_TwinEnemy(void* enemy, int32_t cap);
int32_t SFModBoss_KatinaHatchEnemies(void);
int32_t SFModBoss_FoBombDelay(void);
void SFModBoss_FoBombCountdown(int32_t* countdown);
// Sector Z: missiles from any side - (dx, dz) along a missile's way in (z in the original), the scene's camera
float SFModBoss_SzAlongWay(void* missile, float dx, float dz);
void SFModBoss_SzHitBy(void* missile);
void SFModBoss_SzHitCamera(float* eyeX, float* eyeZ);

// Andross (the head is OBJ_BOSS_AND_ANDROSS, the brain OBJ_BOSS_AND_BRAIN; the escape follows the brain)
bool SFModBoss_AndrossNextAttack(void* head);
void SFModBoss_AndrossTick(void* head, int32_t initialState);
void SFModBoss_BrainHit(void* brain);
void SFModBoss_AndrossEscapeSetup(void);
float SFModBoss_JamesFaster(float value);

// Sector X
void SFModBoss_SpyborgFaster(void* boss, int32_t kind, int32_t keyFrame);
float SFModBoss_SpyborgFistTurn(void* boss, float step, bool left);
float SFModBoss_SpyborgFistSpeed(void);
int32_t SFModBoss_SpyborgEyeEnd(int32_t end);
void SFModBoss_SpyborgEyeSpread(void);
bool SFModBoss_SpyborgNoTaunt(void);
int32_t SFModBoss_SpyborgSlippyTime(int32_t frames);

// tests only (SFMOD_TEST_JUMP_OBJ): Play_Init starts the level at an object of its list
void SFModBoss_TestCheckpoint(void);

#ifdef __cplusplus
}
#endif
