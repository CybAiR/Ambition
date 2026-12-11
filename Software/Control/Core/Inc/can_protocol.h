#ifndef CAN_PROTOCOL_H
#define CAN_PROTOCOL_H
#include "main.h"
#define CAN_GLOBAL_ESTOP 0x001U
#define CAN_DRILL_PING 0x200U
#define CAN_DRILL_MANUAL_CMD 0x201U
#define CAN_DRILL_SEQ_CMD 0x202U
#define CAN_DRILL_STATE 0x210U /* reserved, stage 2 */
#define CAN_DRILL_PONG 0x212U
#define CAN_DRILL_LOAD_CELLS 0x213U /* reserved, stage 2 */
HAL_StatusTypeDef CAN_Protocol_Init(void);
#endif
