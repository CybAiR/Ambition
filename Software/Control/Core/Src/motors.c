#include "main.h"
#include "drill_config.h"
#include "motors.h"
#include "limits.h"

typedef struct {
    TIM_TypeDef *tim;
    GPIO_TypeDef *dir_port,*sleep_port;
    uint16_t dir_pin,sleep_pin;
    uint8_t down_high, awake, running;
    int8_t sign, blocked;
    uint16_t hz;
    uint32_t ready_at;
} Axis;
static Axis ax[2] = {
    {.tim=TIM1,.dir_port=AXIS1_DIR_GPIO_Port,.sleep_port=AXIS1_SLEEP_GPIO_Port,.dir_pin=AXIS1_DIR_Pin,.sleep_pin=AXIS1_SLEEP_Pin,.down_high=AXIS1_DOWN_HIGH},
    {.tim=TIM16,.dir_port=AXIS2_DIR_GPIO_Port,.sleep_port=AXIS2_SLEEP_GPIO_Port,.dir_pin=AXIS2_DIR_Pin,.sleep_pin=AXIS2_SLEEP_Pin,.down_high=AXIS2_DOWN_HIGH}
};
static int32_t dc_milli; /* permille * 1000, exact ramp accumulator */
static int8_t dc_sign, dc_last_sign;
static uint32_t dc_zero_at;
static uint8_t dc_zero_valid;
static int8_t signof(int32_t v) { return (v>0)-(v<0); }
static uint32_t magnitude(int32_t v) { return (uint32_t)(v<0?-v:v); }
static uint8_t reached(uint32_t now,uint32_t deadline) { return (int32_t)(now-deadline)>=0; }
static void pin(GPIO_TypeDef *p,uint16_t b,uint8_t v) { HAL_GPIO_WritePin(p,b,v?GPIO_PIN_SET:GPIO_PIN_RESET); }
static void axis_stop(Axis *a) {
    a->tim->BDTR &= ~TIM_BDTR_MOE;
    a->tim->CR1 &= ~TIM_CR1_CEN;
    a->tim->CCR1=0;
    a->tim->EGR=TIM_EGR_UG;
    a->tim->SR=0;
    a->hz=0; a->running=0;
}
static void axis_pwm(Axis *a,uint16_t hz) {
    uint32_t period=AXIS_TIMER_HZ/hz;
    if (!a->running) {
        a->tim->CR1 &= ~(TIM_CR1_CEN|TIM_CR1_UDIS);
        a->tim->ARR=period-1U; a->tim->CCR1=period/2U;
        a->tim->CNT=0; a->tim->EGR=TIM_EGR_UG; a->tim->SR=0;
        a->tim->CCER |= TIM_CCER_CC1E;
        a->tim->BDTR |= TIM_BDTR_MOE;
        a->tim->CR1 |= TIM_CR1_CEN;
        a->running=1;
    } else if (a->hz!=hz) {
        /* Prevent a hardware update event between the paired preload writes. */
        a->tim->CR1 |= TIM_CR1_UDIS;
        a->tim->ARR=period-1U; a->tim->CCR1=period/2U;
        a->tim->CR1 &= ~TIM_CR1_UDIS;
    }
    a->hz=hz;
}
static uint8_t limit_for(unsigned i,int8_t s) { return s>0 ? Limits_Active(2*i+1) : Limits_Active(2*i); }
static void axis_tick(unsigned i,int16_t cmd,uint32_t now) {
    Axis *a=&ax[i]; int8_t desired=signof(cmd);
    if (!desired || desired!=a->blocked) a->blocked=0;
    if (a->running && limit_for(i,a->sign)) { a->blocked=a->sign; axis_stop(a); }
    if (desired && (limit_for(i,desired)||a->blocked==desired)) { a->blocked=desired; desired=0; }
    uint32_t goal=desired ? magnitude(cmd)*AXIS_MAX_HZ/1000U : 0U;
    if (goal && goal<AXIS_MIN_HZ) goal=AXIS_MIN_HZ;
    if (a->running && desired!=a->sign) goal=0;
    if (!goal) {
        if(a->running) {
            if(a->hz<=AXIS_MIN_HZ+AXIS_RAMP_HZ_PER_MS) axis_stop(a);
            else axis_pwm(a,(uint16_t)(a->hz-AXIS_RAMP_HZ_PER_MS));
        }
        return;
    }
    if (!a->awake) {
        pin(a->dir_port,a->dir_pin,desired>0?a->down_high:!a->down_high);
        a->sign=desired; pin(a->sleep_port,a->sleep_pin,1); a->awake=1;
        a->ready_at=now+AXIS_WAKE_MS; return;
    }
    if (!a->running && a->sign!=desired) {
        pin(a->dir_port,a->dir_pin,desired>0?a->down_high:!a->down_high);
        a->sign=desired; a->ready_at=now+AXIS_DIR_SETTLE_MS; return;
    }
    if (!reached(now,a->ready_at)) return;
    uint32_t hz=a->hz;
    if (!a->running) hz=AXIS_MIN_HZ;
    else if(hz<goal) { hz+=AXIS_RAMP_HZ_PER_MS; if(hz>goal) hz=goal; }
    else if(hz>goal) { if(hz-goal<=AXIS_RAMP_HZ_PER_MS) hz=goal; else hz-=AXIS_RAMP_HZ_PER_MS; }
    axis_pwm(a,(uint16_t)hz);
}
static void dc_off(void) {
    pin(DRILL_EN_GPIO_Port,DRILL_EN_Pin,0);
    TIM2->CCER &= ~(TIM_CCER_CC1E|TIM_CCER_CC2E);
    TIM2->CR1 &= ~TIM_CR1_CEN;
    TIM2->CCR1=0; TIM2->CCR2=0;
    TIM2->EGR=TIM_EGR_UG; TIM2->SR=0;
}
static void dc_output(int8_t dir,uint32_t duty) {
    uint32_t c=DRILL_PWM_PERIOD*duty/1000U;
    uint8_t rpwm=(dir>0)==DRILL_FORWARD_RPWM;
    if(!c) { dc_off(); return; }
    TIM2->CR1 |= TIM_CR1_UDIS;
    TIM2->CCR1=rpwm?c:0; TIM2->CCR2=rpwm?0:c;
    TIM2->CR1 &= ~TIM_CR1_UDIS;
    if (!(TIM2->CCER & (TIM_CCER_CC1E|TIM_CCER_CC2E))) {
        TIM2->EGR=TIM_EGR_UG; TIM2->SR=0;
        TIM2->CCER |= TIM_CCER_CC1E|TIM_CCER_CC2E;
        TIM2->CR1 |= TIM_CR1_CEN;
    }
    pin(DRILL_EN_GPIO_Port,DRILL_EN_Pin,1);
}
static int32_t dc_goal(int16_t cmd) {
    if(cmd<0 && !DRILL_ALLOW_REVERSE) return 0;
    return (int32_t)cmd*DRILL_MAX_DUTY; /* max 800000 */
}
static void dc_tick(int16_t cmd,uint32_t now) {
    int32_t target=dc_goal(cmd); int8_t want=signof(target);
    int32_t mag=(int32_t)magnitude(target);
    if(dc_milli && want!=dc_sign) mag=0;
    if (!dc_milli && want) {
        if (dc_last_sign && want!=dc_last_sign && (!dc_zero_valid || (uint32_t)(now-dc_zero_at)<DRILL_REVERSE_COAST_MS)) return;
        dc_sign=want;
    }
    if(dc_milli<mag) {
        dc_milli+=(int32_t)(DRILL_MAX_DUTY*1000U/DRILL_RAMP_UP_MS);
        if(dc_milli>mag) dc_milli=mag;
    } else if(dc_milli>mag) {
        dc_milli-=(int32_t)(DRILL_MAX_DUTY*1000U/DRILL_RAMP_DOWN_MS);
        if(dc_milli<mag) dc_milli=mag;
    }
    if(dc_milli) { dc_last_sign=dc_sign; dc_zero_valid=0; dc_output(dc_sign,(uint32_t)dc_milli/1000U); }
    else { if(dc_last_sign&&!dc_zero_valid) {dc_zero_at=now;dc_zero_valid=1;} dc_sign=0; dc_off(); }
}
void Motors_Init(void) {
    /* CubeMX must configure PWM mode/preload and inactive idle states. */
    TIM1->BDTR |= TIM_BDTR_OSSI|TIM_BDTR_OSSR;
    TIM16->BDTR |= TIM_BDTR_OSSI|TIM_BDTR_OSSR;
    Motors_HardStop(); dc_last_sign=0; dc_zero_valid=0;
}
void Motors_HardStop(void) {
    pin(DRILL_EN_GPIO_Port,DRILL_EN_Pin,0);
    for(unsigned i=0;i<2;i++) { pin(ax[i].sleep_port,ax[i].sleep_pin,0); axis_stop(&ax[i]); ax[i].awake=0; ax[i].blocked=0; }
    dc_off(); dc_milli=0; dc_sign=0;
}
void Motors_StopMotion(void) {
    /* Keep stepper coils energized if already awake. */
    for(unsigned i=0;i<2;i++) {axis_stop(&ax[i]); ax[i].blocked=0;}
    dc_off(); dc_milli=0; dc_sign=0;
}
void Motors_Tick(int16_t dc,int16_t a1,int16_t a2,uint32_t now) {axis_tick(0,a1,now);axis_tick(1,a2,now);dc_tick(dc,now);}
uint8_t Motors_AxisStopped(unsigned i) {return i<2U&&!ax[i].running;}
uint8_t Motors_AxisRunning(unsigned i) {return i<2U&&ax[i].running;}
uint8_t Motors_DCStopped(void) {return dc_milli==0;}
uint8_t Motors_DCAttained(int16_t cmd) {int32_t goal=dc_goal(cmd);return dc_milli==(int32_t)magnitude(goal)&&(!goal||dc_sign==signof(goal));}
uint8_t Motors_Stopped(void) {return Motors_DCStopped()&&Motors_AxisStopped(0)&&Motors_AxisStopped(1);}
