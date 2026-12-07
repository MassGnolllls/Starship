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

#ifdef __cplusplus
}
#endif
