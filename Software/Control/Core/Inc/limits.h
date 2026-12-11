#ifndef DRILL_LIMITS_H
#define DRILL_LIMITS_H
#include <stdint.h>
void Limits_Init(void);
void Limits_Tick(void);
uint8_t Limits_Active(unsigned index);
uint8_t Limits_Confirmed(unsigned index);
uint8_t Limits_Conflict(void);
uint8_t Limits_ResetBlocked(void);
#endif
