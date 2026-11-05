//*****************************************************************************
//
// board.c - Clock, SysTick and LED setup for the LaunchPad.
//
//*****************************************************************************

#include "inc/hw_ints.h"
#include "inc/hw_types.h"
#include "driverlib/fpu.h"
#include "driverlib/interrupt.h"
#include "driverlib/rom.h"
#include "driverlib/sysctl.h"
#include "driverlib/systick.h"
#include "board.h"

static volatile uint32_t g_ulMillis;

void
SysTickIntHandler(void)
{
    g_ulMillis++;
}

uint32_t
board_millis(void)
{
    return(g_ulMillis);
}

void
board_led(uint8_t ucLeds, int bOn)
{
    ROM_GPIOPinWrite(GPIO_PORTF_BASE, ucLeds, bOn ? ucLeds : 0);
}

void
board_init(void)
{
    ROM_FPULazyStackingEnable();

    //
    // 80 MHz from the PLL (400 MHz / 2 / 2.5).  The flash driverlib is used
    // because the RA1 ROM version does not handle SYSDIV_2_5.
    //
    SysCtlClockSet(SYSCTL_SYSDIV_2_5 | SYSCTL_USE_PLL | SYSCTL_XTAL_16MHZ |
                   SYSCTL_OSC_MAIN);

    //
    // LEDs.
    //
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOF);
    ROM_GPIOPinTypeGPIOOutput(GPIO_PORTF_BASE, LED_RED | LED_BLUE | LED_GREEN);
    board_led(LED_RED | LED_BLUE | LED_GREEN, 0);

    //
    // 1 ms system tick.
    //
    ROM_SysTickPeriodSet(SYSCLK_HZ / 1000);
    ROM_IntPrioritySet(FAULT_SYSTICK, PRIO_SYSTICK);
    ROM_SysTickIntEnable();
    ROM_SysTickEnable();

    ROM_IntMasterEnable();
}
