#include "drill_system.h"
#include "drill_config.h"
#include "limits.h"
#include "motors.h"

typedef enum { P_SPIN, P_DOWN1, P_STOP1, P_DOWN2, P_STOP2, P_UP2, P_UP1, P_DCSTOP, P_COAST, P_REVERSE, P_FINAL } Phase;
static volatile DrillState state;
static uint32_t now,last_link,phase_at,travel_at;
static uint8_t travel_started, tick_seen;
static int16_t cmd[3];
static Phase phase;
static uint32_t lock(void) {uint32_t p=__get_PRIMASK();__disable_irq();return p;}
static void unlock(uint32_t p) {__set_PRIMASK(p);}
static uint8_t locked(void) {return state==SAFETY_ESTOP||state==SAFETY_FAULT;}
static void clear_commands(void) {cmd[0]=cmd[1]=cmd[2]=0;}
static void trip(DrillState s) {if(state!=SAFETY_ESTOP)state=s;clear_commands();Motors_HardStop();}
void DrillSystem_EStop(void) {uint32_t p=lock();trip(SAFETY_ESTOP);unlock(p);}
void DrillSystem_Fault(void) {uint32_t p=lock();trip(SAFETY_FAULT);unlock(p);}
DrillState DrillSystem_State(void) {return state;}
void DrillSystem_Init(void) {uint32_t p=lock();state=SAFETY_IDLE;now=last_link=0;tick_seen=0;clear_commands();Limits_Init();Motors_Init();unlock(p);}
void DrillSystem_Heartbeat(void) {uint32_t p=lock();last_link=now;unlock(p);}
static uint8_t limit_for(unsigned motor,int16_t val) {return motor>0&&val&&Limits_Active(2U*(motor-1U)+(val>0?1U:0U));}
DrillResult DrillSystem_Set(unsigned motor,int16_t val) {
    uint32_t p=lock(); DrillResult r=DRILL_OK;
    if(motor>2U||val < -1000||val>1000)r=DRILL_INVALID;
    else if(locked())r=DRILL_LOCKED;
    else if(state==SAFETY_AUTO)r=DRILL_BUSY;
    else if(!motor&&val<0&&!DRILL_ALLOW_REVERSE)r=DRILL_REVERSE_DISABLED;
    else if(limit_for(motor,val))r=DRILL_LIMIT;
    else {cmd[motor]=val;last_link=now;state=SAFETY_MANUAL;}
    unlock(p);return r;
}
DrillResult DrillSystem_Stop(void) {
    uint32_t p=lock();DrillResult r=DRILL_LOCKED;
    if(!locked()){clear_commands();Motors_StopMotion();state=SAFETY_IDLE;r=DRILL_OK;}
    unlock(p);return r;
}
DrillResult DrillSystem_Reset(void) {
    uint32_t p=lock(); DrillResult r=DRILL_OK;
    if(!tick_seen)r=DRILL_NOT_READY;
    else if(!locked() && (state!=SAFETY_IDLE || !Motors_Stopped()))r=DRILL_BUSY;
    else if(Limits_ResetBlocked())r=DRILL_LIMIT;
    else {
        clear_commands();
        Motors_HardStop();
        /* Preserve the motor driver's coast history and the monotonic clock. */
        phase=P_SPIN; phase_at=travel_at=last_link=now; travel_started=0;
        state=SAFETY_IDLE;
    }
    unlock(p);return r;
}
static void set_phase(Phase next) {phase=next;phase_at=now;travel_started=0;}
DrillResult DrillSystem_DemoStart(void) {
    uint32_t p=lock();DrillResult r=DRILL_BUSY;
    if(locked())r=DRILL_LOCKED;
    else if(state==SAFETY_IDLE&&Motors_Stopped()) {
        if(!Limits_Confirmed(0)||!Limits_Confirmed(2)||Limits_Active(1)||Limits_Active(3))r=DRILL_LIMIT;
        else {clear_commands();last_link=now;state=SAFETY_AUTO;set_phase(P_SPIN);r=DRILL_OK;}
    }
    unlock(p);return r;
}
static uint8_t age(uint32_t since,uint32_t duration) {return (uint32_t)(now-since)>=duration;}
static void auto_tick(void) {
    int16_t dc=DRILL_DEMO_CMD,a1=0,a2=0;
    if(age(phase_at,DEMO_PHASE_TIMEOUT_MS)) {trip(SAFETY_FAULT);return;}
    switch(phase) {
    case P_SPIN:
        if(Motors_DCAttained(dc))set_phase(P_DOWN1);
        break;
    case P_DOWN1:
        if(Motors_AxisRunning(0)&&!travel_started){travel_started=1;travel_at=now;}
        if(Limits_Active(1)||(travel_started&&age(travel_at,DEMO_DOWN_MS)))set_phase(P_STOP1);
        else a1=DEMO_AXIS_CMD;
        break;
    case P_STOP1:
        if(Motors_AxisStopped(0)) {if(Limits_Active(0)){trip(SAFETY_FAULT);return;}set_phase(P_DOWN2);}
        break;
    case P_DOWN2:
        if(Motors_AxisRunning(1)&&!travel_started){travel_started=1;travel_at=now;}
        if(Limits_Active(3)||(travel_started&&age(travel_at,DEMO_DOWN_MS)))set_phase(P_STOP2);
        else a2=DEMO_AXIS_CMD;
        break;
    case P_STOP2:
        if(Motors_AxisStopped(1)) {if(Limits_Active(2)){trip(SAFETY_FAULT);return;}set_phase(P_UP2);}
        break;
    case P_UP2:
        if(Limits_Active(2)) {if(Limits_Confirmed(2)&&Motors_AxisStopped(1))set_phase(P_UP1);}
        else a2=-DEMO_AXIS_CMD;
        break;
    case P_UP1:
        if(Limits_Active(0)) {if(Limits_Confirmed(0)&&Motors_AxisStopped(0))set_phase(P_DCSTOP);}
        else a1=-DEMO_AXIS_CMD;
        break;
    case P_DCSTOP:
        dc=0;
        if(Motors_DCStopped())set_phase(DRILL_ALLOW_REVERSE?P_COAST:P_FINAL);
        break;
    case P_COAST:
        dc=0;if(age(phase_at,DRILL_REVERSE_COAST_MS))set_phase(P_REVERSE);
        break;
    case P_REVERSE:
        dc=-DRILL_DEMO_CMD;
        if(Motors_DCAttained(dc)&&!travel_started){travel_started=1;travel_at=now;}
        if(travel_started&&age(travel_at,DEMO_SPINDLE_RUN_MS)){dc=0;set_phase(P_FINAL);}
        break;
    case P_FINAL:
        dc=0;if(Motors_Stopped()){clear_commands();state=SAFETY_IDLE;}
        break;
    default:trip(SAFETY_FAULT);return;
    }
    Motors_Tick(dc,a1,a2,now);
}
void DrillSystem_Tick1ms(void) {
    uint32_t p=lock();++now;tick_seen=1;Limits_Tick();
    if(locked())goto out;
    if(Limits_Conflict()){trip(SAFETY_FAULT);goto out;}
#if UART_LINK_TIMEOUT_MS > 0
    if((state==SAFETY_MANUAL||state==SAFETY_AUTO)&&age(last_link,UART_LINK_TIMEOUT_MS)){trip(SAFETY_FAULT);goto out;}
#endif
    if(state==SAFETY_AUTO)auto_tick();
    else {
        /* First deliver the active limit to the driver, then clear the command.
           This stops STEP immediately and prevents restarting after release. */
        Motors_Tick(cmd[0],cmd[1],cmd[2],now);
        for(unsigned i=1;i<=2;i++)if(limit_for(i,cmd[i]))cmd[i]=0;
        if(!cmd[0]&&!cmd[1]&&!cmd[2]&&Motors_Stopped())state=SAFETY_IDLE;
    }
out:unlock(p);
}
