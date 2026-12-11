#ifndef DRILL_BENCH_H
#define DRILL_BENCH_H
/* 1 = standalone UART bench. CAN E-STOP and CAN faults remain active.
   0 = original CAN control, UART diagnostics only. Rebuild before deployment. */
#define DRILL_UART_BENCH 1
#endif
