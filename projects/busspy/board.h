//*****************************************************************************
//
// board.h - EK-LM4F120XL LaunchPad pin assignment and board helpers.
//
// All pins used by the sniffers are collected here so that they can be moved
// in one place.  The LaunchPad header names are given in brackets.
//
//   I2C sniffer (GPIO port E, AHB aperture, edge interrupts)
//     SCL  PE4  [J1.5]
//     SDA  PE5  [J1.6]
//
//   SPI sniffer (two SSI peripherals in slave/receive-only mode + uDMA)
//     SCLK PA2 (SSI0Clk) [J2.10] and PB4 (SSI2Clk) [J1.7]
//     CS   PA3 (SSI0Fss) [J2.9]  and PB5 (SSI2Fss) [J1.2] and PC4 [J4.4]
//     MOSI PA4 (SSI0Rx)  [J2.8]
//     MISO PB6 (SSI2Rx)  [J2.7]
//
//   PC4 is a plain GPIO that sees CS to mark frame boundaries.
//   Note: on the LaunchPad PB6 is tied to PD0 through R9.  PD0 is left as an
//   input so it does not disturb MISO.
//
//   Console: USB device port (CDC ACM) or UART0 via the ICDI debug port.
//   LEDs:    PF1 red (overflow), PF2 blue (activity), PF3 green (capturing).
//
//*****************************************************************************

#ifndef __BOARD_H__
#define __BOARD_H__

#include <stdint.h>

#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"

//
// System clock.  SSI slave mode can receive up to SYSCLK_HZ / 12 (6.67 MHz).
//
#define SYSCLK_HZ           80000000UL

//
// I2C sniffer pins.  SCL and SDA must be on the same port.
//
#define I2C_SNIFF_PERIPH    SYSCTL_PERIPH_GPIOE
#define I2C_SNIFF_PORT      GPIO_PORTE_AHB_BASE
#define I2C_SNIFF_INT       INT_GPIOE
#define I2C_SNIFF_SCL       GPIO_PIN_4
#define I2C_SNIFF_SDA       GPIO_PIN_5

//
// SPI sniffer: CS monitor GPIO.
//
#define SPI_CS_PERIPH       SYSCTL_PERIPH_GPIOC
#define SPI_CS_PORT         GPIO_PORTC_AHB_BASE
#define SPI_CS_INT          INT_GPIOC
#define SPI_CS_PIN          GPIO_PIN_4

//
// LEDs.
//
#define LED_RED             GPIO_PIN_1
#define LED_BLUE            GPIO_PIN_2
#define LED_GREEN           GPIO_PIN_3

//
// Interrupt priorities (upper 3 bits used, lower value = higher priority).
// The I2C bit sampler must never be delayed by anything else.
//
#define PRIO_I2C_SNIFF      0x00
#define PRIO_SPI_DMA        0x20
#define PRIO_SPI_CS         0x40
#define PRIO_CONSOLE        0x60
#define PRIO_SYSTICK        0x80

void board_init(void);
uint32_t board_millis(void);
void board_led(uint8_t ucLeds, int bOn);

#endif // __BOARD_H__
