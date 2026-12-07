#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "SFModBoss.h"
#include "SFModGame.h"
#include "global.h"

/*
 * Medium and Hard: the rules of the single bosses and missions. Easy is the original game.
 */

static bool sBossDebug = false;

void SFModBoss_NewPlaythrough(void) {
    sBossDebug = getenv("SFMOD_DEBUG_BOSS") != NULL;
}

void SFModBoss_OnNewActor(void* actorPtr) {
    (void) actorPtr;
}

bool SFModBoss_ActorIsBossPart(void* actorPtr) {
    (void) actorPtr;
    return false;
}

bool SFModBoss_ActorHasOwnFireRules(void* actorPtr) {
    (void) actorPtr;
    return false;
}

bool SFModBoss_IsToughFighter(void* actorPtr) {
    (void) actorPtr;
    return false;
}

void SFModBoss_Update(void) {
}
