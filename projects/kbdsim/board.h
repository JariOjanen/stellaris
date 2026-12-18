//*****************************************************************************
//
// board.h - EK-LM4F120XL LaunchPad pin assignment and board helpers.
//
// The LaunchPad header names are given in brackets.
//
//   TCA8418 bus side (I2C1 in slave mode)
//     SCL  PA6  [J1.9]
//     SDA  PA7  [J1.10]
//     INT  PA5  [J1.8]   open drain, active low (weak pull-up enabled)
//
//   Device admin button
//     ADM  PB4  [J1.7]   open drain, active low (weak pull-up enabled)
//
//   Device reset
//     RST  PB5  [J1.2]   open drain, active low (weak pull-up enabled)
//
//   Console: USB device port (CDC ACM) or UART0 via the ICDI debug port.
//   LEDs:    PF1 red (FIFO overflow), PF2 blue (INT asserted),
//            PF3 green (I2C access).
//
//*****************************************************************************

#ifndef __BOARD_H__
#define __BOARD_H__

#include <stdint.h>

#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"

#define SYSCLK_HZ           80000000UL

//
// I2C slave.  0x34 is the fixed 7-bit address of the TCA8418.
//
#define TCA_I2C_ADDR        0x35
#define TCA_I2C_BASE        I2C1_SLAVE_BASE
#define TCA_I2C_INT         INT_I2C1
#define TCA_I2C_PERIPH      SYSCTL_PERIPH_I2C1
#define TCA_I2C_GPIO_PERIPH SYSCTL_PERIPH_GPIOA
#define TCA_I2C_PORT        GPIO_PORTA_BASE
#define TCA_I2C_SCL         GPIO_PIN_6
#define TCA_I2C_SDA         GPIO_PIN_7
#define TCA_I2C_SCL_CFG     GPIO_PA6_I2C1SCL
#define TCA_I2C_SDA_CFG     GPIO_PA7_I2C1SDA

//
// INT output.
//
#define TCA_INT_PORT        GPIO_PORTA_BASE
#define TCA_INT_PIN         GPIO_PIN_5

//
// Admin button output, pulls the line to GND like the real button.
//
#define ADM_PERIPH          SYSCTL_PERIPH_GPIOB
#define ADM_PORT            GPIO_PORTB_BASE
#define ADM_PIN             GPIO_PIN_4

//
// DUT reset output, normally released (high), pulsed low by board_rst().
//
#define RST_PERIPH          SYSCTL_PERIPH_GPIOB
#define RST_PORT            GPIO_PORTB_BASE
#define RST_PIN             GPIO_PIN_5
#define RST_DEFAULT_MS      100

//
// LEDs.
//
#define LED_RED             GPIO_PIN_1
#define LED_BLUE            GPIO_PIN_2
#define LED_GREEN           GPIO_PIN_3

//
// Interrupt priorities (upper 3 bits used, lower value = higher priority).
// The slave stretches SCL while its interrupt is pending, so a late handler
// only slows the bus down.
//
#define PRIO_I2C_SLAVE      0x00
#define PRIO_CONSOLE        0x60
#define PRIO_SYSTICK        0x80

void board_init(void);
uint32_t board_millis(void);

//
// Why the LaunchPad last reset: the RESC bits (SYSCTL_CAUSE_*, plus
// BOARD_CAUSE_MOSCFAIL) as board_init() found them.  board_init() clears
// RESC afterwards, so the next reset reports only its own cause.
//
#define BOARD_CAUSE_MOSCFAIL    0x00010000  // RESC.MOSCFAIL, main oscillator failed
uint32_t board_reset_cause(void);
void board_led(uint8_t ucLeds, int bOn);

//
// Admin button: bOn pulls the line low (pressed), otherwise released.
//
void board_adm(int bOn);
int board_adm_get(void);

//
// DUT reset: pull the line low for ulMs milliseconds, then release it.
// Returns at once, the SysTick handler ends the pulse.
//
void board_rst(uint32_t ulMs);
int board_rst_active(void);

#endif // __BOARD_H__
