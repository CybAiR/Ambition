#include "can_protocol.h"
#include "can.h"
#include "drill_system.h"
#include "drill_bench.h"
static HAL_StatusTypeDef filter(uint32_t bank,uint32_t id,uint32_t fifo) {
    CAN_FilterTypeDef f={0};f.FilterBank=bank;f.FilterMode=CAN_FILTERMODE_IDMASK;
    f.FilterScale=CAN_FILTERSCALE_32BIT;f.FilterIdHigh=id<<5;f.FilterMaskIdHigh=0xFFE0;
    f.FilterIdLow=0;f.FilterMaskIdLow=0x0004; /* IDE=0; allow RTR E-STOP conservatively */
    f.FilterFIFOAssignment=fifo;f.FilterActivation=ENABLE;f.SlaveStartFilterBank=14;
    return HAL_CAN_ConfigFilter(&hcan1,&f);
}
HAL_StatusTypeDef CAN_Protocol_Init(void) {
    if(filter(0,CAN_GLOBAL_ESTOP,CAN_FILTER_FIFO0)!=HAL_OK ||
       filter(1,CAN_DRILL_PING,CAN_FILTER_FIFO1)!=HAL_OK ||
       filter(2,CAN_DRILL_MANUAL_CMD,CAN_FILTER_FIFO1)!=HAL_OK ||
       filter(3,CAN_DRILL_SEQ_CMD,CAN_FILTER_FIFO1)!=HAL_OK)return HAL_ERROR;
    if(HAL_CAN_Start(&hcan1)!=HAL_OK)return HAL_ERROR;
    return HAL_CAN_ActivateNotification(&hcan1,CAN_IT_RX_FIFO0_MSG_PENDING|CAN_IT_RX_FIFO1_MSG_PENDING|CAN_IT_RX_FIFO0_OVERRUN|CAN_IT_RX_FIFO1_OVERRUN|CAN_IT_BUSOFF|CAN_IT_ERROR);
}
#if !DRILL_UART_BENCH
static void pong(uint8_t counter) {
    CAN_TxHeaderTypeDef h={0};uint8_t data[8]={counter,(uint8_t)DrillSystem_State()};uint32_t mailbox;
    h.StdId=CAN_DRILL_PONG;h.IDE=CAN_ID_STD;h.RTR=CAN_RTR_DATA;h.DLC=2;
    if(HAL_CAN_GetTxMailboxesFreeLevel(&hcan1)) (void)HAL_CAN_AddTxMessage(&hcan1,&h,data,&mailbox);
}
static int16_t i16le(const uint8_t *d) {uint16_t v=(uint16_t)d[0]|((uint16_t)d[1]<<8);return (int16_t)(v>=32768U?(int32_t)v-65536:(int32_t)v);}
#endif
void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *h) {
    if(h->Instance!=CAN1)return;
    CAN_RxHeaderTypeDef rx;uint8_t data[8];
    if(HAL_CAN_GetRxMessage(h,CAN_RX_FIFO0,&rx,data)!=HAL_OK){DrillSystem_Fault();return;}
    if(rx.IDE==CAN_ID_STD&&rx.StdId==CAN_GLOBAL_ESTOP)DrillSystem_EStop();
}
void HAL_CAN_RxFifo1MsgPendingCallback(CAN_HandleTypeDef *h) {
    if(h->Instance!=CAN1)return;
    CAN_RxHeaderTypeDef rx;uint8_t data[8];
    if(HAL_CAN_GetRxMessage(h,CAN_RX_FIFO1,&rx,data)!=HAL_OK){DrillSystem_Fault();return;}
    /* Bench is the only motion-command source; FIFO0 E-STOP is unchanged. */
#if !DRILL_UART_BENCH
    if(rx.IDE!=CAN_ID_STD||rx.RTR!=CAN_RTR_DATA)return;
    switch(rx.StdId) {
    case CAN_DRILL_PING:if(rx.DLC==1){DrillSystem_Ping(data[0]);pong(data[0]);}break;
    case CAN_DRILL_MANUAL_CMD:if(rx.DLC==8&&data[6]==0)DrillSystem_Manual(i16le(data),i16le(data+2),i16le(data+4),data[7]);break;
    case CAN_DRILL_SEQ_CMD:if(rx.DLC==1)DrillSystem_Sequence(data[0]);break;
    default:break;
    }
#endif
}
void HAL_CAN_ErrorCallback(CAN_HandleTypeDef *h) {
    if(h->Instance==CAN1&&(HAL_CAN_GetError(h)&(HAL_CAN_ERROR_BOF|HAL_CAN_ERROR_RX_FOV0|HAL_CAN_ERROR_RX_FOV1)))DrillSystem_Fault();
}
