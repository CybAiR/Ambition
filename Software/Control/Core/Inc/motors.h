#ifndef DRILL_MOTORS_H
#define DRILL_MOTORS_H
#include <stdint.h>
void Motors_Init(void);
void Motors_HardStop(void); /* no torque on axes; hardware support required */
void Motors_StopMotion(void); /* stop pulses, retain existing axis holding torque */
void Motors_Tick(int16_t dc,int16_t a1,int16_t a2,uint32_t now);
uint8_t Motors_AxisStopped(unsigned i);
uint8_t Motors_AxisRunning(unsigned i);
uint8_t Motors_DCStopped(void);
uint8_t Motors_DCAttained(int16_t cmd);
uint8_t Motors_Stopped(void);
#endif
