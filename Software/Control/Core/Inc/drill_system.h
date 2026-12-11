#ifndef DRILL_SYSTEM_H
#define DRILL_SYSTEM_H
#include "main.h"
typedef enum { SAFETY_WAIT_PING=0, SAFETY_IDLE=1, SAFETY_ESTOP=2, SAFETY_FAULT=3, SAFETY_MANUAL=4, SAFETY_AUTO=5 } DrillState;
void DrillSystem_Init(void);
void DrillSystem_Tick1ms(void);
void DrillSystem_EStop(void);
void DrillSystem_Fault(void);
typedef enum { DRILL_OK, DRILL_LOCKED, DRILL_LIMIT, DRILL_REVERSE_DISABLED, DRILL_BUSY, DRILL_INVALID, DRILL_NOT_READY } DrillResult;
void DrillSystem_Heartbeat(void);
DrillResult DrillSystem_Set(unsigned motor, int16_t cmd);
DrillResult DrillSystem_Stop(void);
DrillResult DrillSystem_Reset(void);
DrillResult DrillSystem_DemoStart(void);
DrillState DrillSystem_State(void);
#endif
