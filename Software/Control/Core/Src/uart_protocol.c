#include "uart_protocol.h"
#include "main.h"
#include "usart.h"
#include "tim.h"
#include "drill_system.h"
#include "drill_config.h"
#include "limits.h"
#include "motors.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <ctype.h>

#define WATCH_PERIOD_MS 500U
#define RX_SIZE 96U
static char line[RX_SIZE];
static unsigned used;
static uint8_t discard, watch;
static uint32_t last_watch;
#define RX_RING_SIZE 256U
static uint8_t rx_byte, rx_ring[RX_RING_SIZE];
static volatile uint16_t rx_head,rx_tail;
static volatile uint8_t rx_error;

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h)
{
    if(h->Instance!=USART2) return;
    uint16_t next=(uint16_t)((rx_head+1U)%RX_RING_SIZE);
    if(next==rx_tail) rx_error=1;
    else {rx_ring[rx_head]=rx_byte; rx_head=next;}
    if(HAL_UART_Receive_IT(h,&rx_byte,1)!=HAL_OK) rx_error=1;
}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *h)
{
    if(h->Instance==USART2) rx_error=1;
}


static void out(const char *fmt, ...)
{
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        uint16_t len = (uint16_t)((n < (int)sizeof buf) ? n : (int)sizeof buf - 1);
        (void)HAL_UART_Transmit(&huart2, (uint8_t *)buf, len, 50U);
    }
}
static unsigned pin(GPIO_TypeDef *port, uint16_t mask)
{
    return HAL_GPIO_ReadPin(port, mask) == GPIO_PIN_SET;
}
static void limits(void)
{
    unsigned v[4] = {pin(LIMIT_1_GPIO_Port,LIMIT_1_Pin),pin(LIMIT_2_GPIO_Port,LIMIT_2_Pin),
                     pin(LIMIT_3_GPIO_Port,LIMIT_3_Pin),pin(LIMIT_4_GPIO_Port,LIMIT_4_Pin)};
    out("LIMITS active=%s conflict=%u: ",DRILL_LIMIT_ACTIVE_HIGH?"HIGH":"LOW",(unsigned)Limits_Conflict());
    for (unsigned i=0; i<4; ++i)
        out("L%u=%u(%s)%s", i+1, v[i], Limits_Active(i)?"ACTIVE":"FREE",i==3?"\r\n":" ");
}

typedef struct { uint32_t psc,arr,ccr,cr1,ccer,bdtr,ccmr1; } TimerSnapshot;
static TimerSnapshot snapshot(TIM_TypeDef *t, unsigned channel, uint8_t advanced)
{
    TimerSnapshot s;
    uint32_t key=__get_PRIMASK();
    __disable_irq();
    s.psc=t->PSC; s.arr=t->ARR; s.ccr=channel==1?t->CCR1:t->CCR2;
    s.cr1=t->CR1; s.ccer=t->CCER; s.ccmr1=t->CCMR1;
    s.bdtr=advanced?t->BDTR:0;
    __set_PRIMASK(key);
    return s;
}
static unsigned channel_enabled(TimerSnapshot s, unsigned channel, uint8_t advanced)
{
    uint32_t mask = channel==1?TIM_CCER_CC1E:TIM_CCER_CC2E;
    return !!(s.cr1&TIM_CR1_CEN) && !!(s.ccer&mask) && (!advanced || !!(s.bdtr&TIM_BDTR_MOE));
}
/* Nominal PWM period for edge-aligned up-counting, as expected in this project. */
static uint32_t frequency(TimerSnapshot s, uint32_t clk)
{
    uint64_t div=((uint64_t)s.psc+1U)*((uint64_t)s.arr+1U);
    if (s.cr1&TIM_CR1_CMS) return 0; /* unsupported mode: show raw registers */
    return div ? (uint32_t)(clk/div) : 0;
}
static unsigned pwm_tenths(TimerSnapshot s)
{
    uint64_t d=((uint64_t)s.arr+1U);
    uint64_t duty=((uint64_t)s.ccr*1000U)/d;
    return (unsigned)(duty>1000U?1000U:duty);
}
static uint32_t timer_clock(uint8_t apb2)
{
    /* On STM32L432, APB timer clock doubles when APB prescaler is not 1. */
    uint32_t p=apb2?HAL_RCC_GetPCLK2Freq():HAL_RCC_GetPCLK1Freq();
    uint32_t h=HAL_RCC_GetHCLKFreq();
    return p==h?p:2U*p;
}
static unsigned pwm1_config(TimerSnapshot s,unsigned channel)
{
    /* Standard PWM mode 1, output channel and non-inverted polarity. */
    unsigned shift=channel==1?0U:8U;
    uint32_t ccer_p=channel==1?TIM_CCER_CC1P:TIM_CCER_CC2P;
    return ((s.ccmr1>>shift)&3U)==0 && ((s.ccmr1>>(shift+4U))&7U)==6U &&
           !(s.ccmr1 & (1UL<<(channel==1?16U:24U))) && !(s.ccer&ccer_p) &&
           !(s.cr1&(TIM_CR1_CMS|TIM_CR1_DIR));
}
static void axis(unsigned n)
{
    TIM_TypeDef *t=n==1?TIM1:TIM16;
    TimerSnapshot s=snapshot(t,1,1);
    unsigned dir=n==1?pin(AXIS1_DIR_GPIO_Port,AXIS1_DIR_Pin):pin(AXIS2_DIR_GPIO_Port,AXIS2_DIR_Pin);
    unsigned sleep=n==1?pin(AXIS1_SLEEP_GPIO_Port,AXIS1_SLEEP_Pin):pin(AXIS2_SLEEP_GPIO_Port,AXIS2_SLEEP_Pin);
    unsigned en=channel_enabled(s,1,1), mode=pwm1_config(s,1);
    unsigned pulse=en && mode && s.ccr>0U && s.ccr<=s.arr;
    uint32_t f=frequency(s,timer_clock(1));
    out("AXIS%u DIR=%u(%s) SLEEP=%u(%s) STEP=%s nominal=%lu Hz\r\n",
        n,dir,dir==(unsigned)(n==1?AXIS1_DOWN_HIGH:AXIS2_DOWN_HIGH)?"DOWN_LEVEL":"UP_LEVEL",sleep,sleep?"AWAKE":"SLEEP",
        !mode?"MODE_UNVERIFIED":pulse?"PULSES_EXPECTED":"NO_PULSES_EXPECTED",(unsigned long)(pulse?f:0));
    out("  PSC=%lu ARR=%lu CCR1=%lu CH_EN=%u PWM1=%u\r\n",
        (unsigned long)s.psc,(unsigned long)s.arr,(unsigned long)s.ccr,en,mode);
}
static void bts(void)
{
    TimerSnapshot r=snapshot(TIM2,1,0), l=snapshot(TIM2,2,0);
    unsigned en=pin(DRILL_EN_GPIO_Port,DRILL_EN_Pin);
    unsigned rm=pwm1_config(r,1),lm=pwm1_config(l,2);
    unsigned re=channel_enabled(r,1,0),le=channel_enabled(l,2,0);
    unsigned rp=(re&&rm)?pwm_tenths(r):0, lp=(le&&lm)?pwm_tenths(l):0;
    const char *d=(!rm||!lm)?"MODE_UNVERIFIED":!en?"DISABLED":(rp&&lp)?"BOTH_PWM_CHECK":rp?"RPWM":lp?"LPWM":"STOP";
    out("BTS EN=%u RPWM=%u.%u%% LPWM=%u.%u%% CMD=%s\r\n",en,rp/10,rp%10,lp/10,lp%10,d);
    out("  TIM2 nominal=%lu Hz CCR1=%lu CCR2=%lu ARR=%lu CH_EN=%u/%u PWM1=%u/%u\r\n",
        (unsigned long)frequency(r,timer_clock(0)),(unsigned long)r.ccr,(unsigned long)l.ccr,
        (unsigned long)r.arr,re,le,rm,lm);
}
static void status(void)
{
    out("STATE=%d PCLK1=%lu PCLK2=%lu\r\n",(int)DrillSystem_State(),
        (unsigned long)HAL_RCC_GetPCLK1Freq(),(unsigned long)HAL_RCC_GetPCLK2Freq());
}
static void report(void)
{
    out("--- T=%lu ms ---\r\n",(unsigned long)HAL_GetTick());
    status(); limits(); axis(1); axis(2); bts();
}
static const char *state_name(DrillState state)
{
    switch(state){
    case SAFETY_WAIT_PING: return "WAIT_PING";
    case SAFETY_IDLE: return "IDLE";
    case SAFETY_MANUAL: return "MANUAL";
    case SAFETY_AUTO: return "AUTO";
    case SAFETY_ESTOP: return "ESTOP";
    case SAFETY_FAULT: return "FAULT";
    default: return "UNKNOWN";
    }
}
static void result(DrillResult r)
{
    static const char *const names[]={"OK","ERR LOCKED - send RESET","ERR LIMIT","ERR REVERSE DISABLED","ERR BUSY - STOP first","ERR INVALID","ERR NOT READY - check timer"};
    out("%s\r\n",names[r]);
}
static void execute(char *s)
{
    for(char *p=s;*p;p++)*p=(char)toupper((unsigned char)*p);
    if(!strcmp(s,"PING")){DrillSystem_Heartbeat();out("PONG\r\n");}
    else if(!strcmp(s,"STATUS")){status();out("SAFETY=%s MODE=UART\r\n",state_name(DrillSystem_State()));}
    else if(!strcmp(s,"LIMITS"))limits();
    else if(!strcmp(s,"AXIS1"))axis(1);
    else if(!strcmp(s,"AXIS2"))axis(2);
    else if(!strcmp(s,"BTS"))bts();
    else if(!strcmp(s,"TEST"))report();
    else if(!strcmp(s,"WATCH ON")){watch=1;last_watch=HAL_GetTick();out("WATCH ON\r\n");}
    else if(!strcmp(s,"WATCH OFF")){watch=0;out("WATCH OFF\r\n");}
    else if(!strcmp(s,"FAULT")){DrillSystem_Fault();out("FAULT LATCHED\r\n");}
    else if(!strcmp(s,"ESTOP")){DrillSystem_EStop();out("ESTOP LATCHED - send RESET\r\n");}
    else if(!strcmp(s,"RESET")){
        /* RESET must be a separate transaction: reject if another command is queued. */
        uint32_t key=__get_PRIMASK(); __disable_irq();
        uint8_t pending=rx_error;
        for(uint16_t i=rx_tail;i!=rx_head;i=(uint16_t)((i+1U)%RX_RING_SIZE))
            if(rx_ring[i]!='\r' && rx_ring[i]!='\n') {pending=1;break;}
        DrillResult r=pending?DRILL_BUSY:DrillSystem_Reset();
        __set_PRIMASK(key);
        if(pending)out("ERR RESET - send RESET separately\r\n");
        else if(r==DRILL_OK)out("OK RESET - IDLE; motors OFF\r\n");
        else if(r==DRILL_LIMIT)out("ERR RESET - LIMIT CONFLICT\r\n");
        else result(r);
    }
    else if(!strcmp(s,"STOP")||!strcmp(s,"AUTO STOP"))result(DrillSystem_Stop());
    else if(!strcmp(s,"BTS STOP"))result(DrillSystem_Set(0,0));
    else if(!strcmp(s,"BTS START")||!strcmp(s,"BTS FORWARD"))result(DrillSystem_Set(0,UART_DC_CMD));
    else if(!strcmp(s,"BTS REVERSE"))result(DrillSystem_Set(0,-UART_DC_CMD));
    else if(!strcmp(s,"AXIS1 STOP"))result(DrillSystem_Set(1,0));
    else if(!strcmp(s,"AXIS2 STOP"))result(DrillSystem_Set(2,0));
    else if(!strcmp(s,"AXIS1 DOWN")||!strcmp(s,"AXIS1 FORWARD"))result(DrillSystem_Set(1,UART_AXIS_CMD));
    else if(!strcmp(s,"AXIS1 UP")||!strcmp(s,"AXIS1 REVERSE"))result(DrillSystem_Set(1,-UART_AXIS_CMD));
    else if(!strcmp(s,"AXIS2 DOWN")||!strcmp(s,"AXIS2 FORWARD"))result(DrillSystem_Set(2,UART_AXIS_CMD));
    else if(!strcmp(s,"AXIS2 UP")||!strcmp(s,"AXIS2 REVERSE"))result(DrillSystem_Set(2,-UART_AXIS_CMD));
    else if(!strcmp(s,"DEMO START"))result(DrillSystem_DemoStart());
    else if(!strcmp(s,"BENCH ARM"))out("OK - UART READY; ARM NOT REQUIRED\r\n");
    else if(!strcmp(s,"HELP")){
        out("PING STATUS LIMITS AXIS1 AXIS2 BTS TEST WATCH ON/OFF FAULT ESTOP RESET HELP\r\n");
        out("BTS START/FORWARD/REVERSE/STOP | AXIS1 UP/DOWN/STOP | AXIS2 UP/DOWN/STOP | STOP | DEMO START\r\n");
    }else out("ERR UNKNOWN COMMAND\r\n");
}
void UART_Protocol_Init(void)
{
    used=discard=watch=0;rx_head=rx_tail=rx_error=0;last_watch=HAL_GetTick();
    if(HAL_UART_Receive_IT(&huart2,&rx_byte,1)!=HAL_OK){rx_error=1;}
    out("\r\nDRILL V3.1 UART\r\nUART READY - HELP\r\n");
}
void UART_Protocol_Process(void)
{
    if(rx_error){
        uint32_t p=__get_PRIMASK();__disable_irq();
        rx_tail=rx_head;rx_error=0;used=0;discard=1;
        __set_PRIMASK(p);
        DrillSystem_Fault();
        /* HAL may end reception on ORE; restart if needed. */
        if(huart2.RxState==HAL_UART_STATE_READY)
            if(HAL_UART_Receive_IT(&huart2,&rx_byte,1)!=HAL_OK)rx_error=1;
        out("ERR UART RX - send newline, retry; send RESET if FAULT\r\n");
    }
    for(unsigned i=0;i<32 && rx_tail!=rx_head && !rx_error;++i){
        uint8_t b=rx_ring[rx_tail];rx_tail=(uint16_t)((rx_tail+1U)%RX_RING_SIZE);
        if(b=='\r'||b=='\n'){
            if(discard) {DrillSystem_Fault();out("ERR RX LINE - FAULT\r\n");}
            else if(used){line[used]=0;execute(line);}
            used=0;discard=0;
        }else if(!discard){
            if(b<32||b>126||used>=RX_SIZE-1){used=0;discard=1;DrillSystem_Fault();}
            else line[used++]=(char)b;
        }
    }
    if(watch && (uint32_t)(HAL_GetTick()-last_watch)>=WATCH_PERIOD_MS){last_watch=HAL_GetTick();report();}
}
