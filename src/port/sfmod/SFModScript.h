#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

// Actions a level event script sets (bit n = EVACT n); bit 31 when the script couldn't be read
uint32_t SFModScript_Actions(const char* tablePath, int32_t index);

#ifdef __cplusplus
}
#endif
