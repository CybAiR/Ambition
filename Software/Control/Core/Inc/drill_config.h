#ifndef DRILL_CONFIG_H
#define DRILL_CONFIG_H

/* Initial bench parameters, NOT calibrated machine limits. */
#define DRILL_LIMIT_ACTIVE_HIGH 0U /* NC to GND; set 0 for NO */
#define AXIS1_DOWN_HIGH 1U
#define AXIS2_DOWN_HIGH 1AXU
#define DRILL_FORWARD_RPWM 1U
/* Enable only after verifying coast time, spindle/tool retention and unloaded tests. */
#define DRILL_ALLOW_REVERSE 0U
#define DRILL_REVERSE_COAST_MS 2000U
#define DRILL_PWM_PERIOD 4000U
#define DRILL_MAX_DUTY 800U /* permille */
#define DRILL_DEMO_CMD 375 /* 30% actual duty with 80% ceiling */
#define DRILL_RAMP_UP_MS 2000U
#define DRILL_RAMP_DOWN_MS 1000U
#define AXIS_TIMER_HZ 1000000U
#define AXIS_MAX_HZ 800U
#define AXIS_MIN_HZ 50U
#define AXIS_RAMP_HZ_PER_MS 1U
#define AXIS_WAKE_MS 550U
#define AXIS_DIR_SETTLE_MS 2U
#define LIMIT_DEBOUNCE_MS 20U
#define DEMO_AXIS_CMD 375 /* 300 steps/s */
#define DEMO_DOWN_MS 1000U
#define DEMO_PHASE_TIMEOUT_MS 6000U
#define DEMO_SPINDLE_RUN_MS 1000U
/* UART manual defaults: command in permille of configured maximum. */
#define UART_DC_CMD 375 /* actual 30% duty */
#define UART_AXIS_CMD 750 /* 120 steps/s */
/* Optional link-loss protection. 0 = latched manual commands, no heartbeat.
   Set e.g. 1000 and send PING every 250 ms from a supervising controller. */
#define UART_LINK_TIMEOUT_MS 0U
#endif
