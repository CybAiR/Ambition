#include "main.h"
#include "drill_config.h"
#include "limits.h"
static GPIO_TypeDef * const ports[] = {LIMIT_1_GPIO_Port,LIMIT_2_GPIO_Port,LIMIT_3_GPIO_Port,LIMIT_4_GPIO_Port};
static const uint16_t pins[] = {LIMIT_1_Pin,LIMIT_2_Pin,LIMIT_3_Pin,LIMIT_4_Pin};
static uint8_t active[4], on_count[4], off_count[4];
static uint8_t raw(unsigned i) {
    return (HAL_GPIO_ReadPin(ports[i],pins[i]) == GPIO_PIN_SET) == DRILL_LIMIT_ACTIVE_HIGH;
}
void Limits_Init(void) {
    for (unsigned i=0;i<4;i++) { active[i]=raw(i); on_count[i]=off_count[i]=0; }
}
void Limits_Tick(void) {
    for (unsigned i=0;i<4;i++) {
        if (raw(i)) { active[i]=1; off_count[i]=0; if(on_count[i]<LIMIT_DEBOUNCE_MS) ++on_count[i]; }
        else { on_count[i]=0; if(off_count[i]<LIMIT_DEBOUNCE_MS) ++off_count[i]; if(off_count[i]>=LIMIT_DEBOUNCE_MS) active[i]=0; }
    }
}
uint8_t Limits_Active(unsigned i) { return i<4U ? active[i] : 1U; }
uint8_t Limits_Confirmed(unsigned i) { return i<4U && on_count[i]>=LIMIT_DEBOUNCE_MS; }
uint8_t Limits_Conflict(void) { return (Limits_Confirmed(0)&&Limits_Confirmed(1))||(Limits_Confirmed(2)&&Limits_Confirmed(3)); }

/* Do not clear a fault during an unconfirmed or bouncing conflict. */
uint8_t Limits_ResetBlocked(void) {
    return (active[0]&&active[1])||(active[2]&&active[3])||
           (raw(0)&&raw(1))||(raw(2)&&raw(3));
}
