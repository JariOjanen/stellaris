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
static int g_bAdm;
static volatile uint32_t g_ulRstMs;
static uint32_t g_ulResetCause;

void
SysTickIntHandler(void)
{
    g_ulMillis++;

    if(g_ulRstMs && !--g_ulRstMs)
    {
        ROM_GPIOPinWrite(RST_PORT, RST_PIN, RST_PIN);
    }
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
board_adm(int bOn)
{
    g_bAdm = bOn;
    ROM_GPIOPinWrite(ADM_PORT, ADM_PIN, bOn ? 0 : ADM_PIN);
}

int
board_adm_get(void)
{
    return(g_bAdm);
}

void
board_rst(uint32_t ulMs)
{
    if(ulMs == 0)
    {
        ulMs = 1;
    }
    tBoolean bWasDisabled = ROM_IntMasterDisable();
    g_ulRstMs = ulMs;
    ROM_GPIOPinWrite(RST_PORT, RST_PIN, 0);
    if(!bWasDisabled)
    {
        ROM_IntMasterEnable();
    }
}

int
board_rst_active(void)
{
    return(g_ulRstMs != 0);
}

uint32_t
board_reset_cause(void)
{
    return(g_ulResetCause);
}

void
board_init(void)
{
    //
    // RESC accumulates causes until it is cleared, so take it first and
    // clear it: the next reset then shows only its own cause.
    //
    g_ulResetCause = ROM_SysCtlResetCauseGet();
    ROM_SysCtlResetCauseClear(g_ulResetCause);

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
    // Admin button: open drain with weak pull-up, released.
    //
    ROM_SysCtlPeripheralEnable(ADM_PERIPH);
    ROM_GPIOPinWrite(ADM_PORT, ADM_PIN, ADM_PIN);
    ROM_GPIOPinTypeGPIOOutputOD(ADM_PORT, ADM_PIN);
    ROM_GPIOPadConfigSet(ADM_PORT, ADM_PIN, GPIO_STRENGTH_2MA,
                         GPIO_PIN_TYPE_OD_WPU);

    //
    // DUT reset: open drain with weak pull-up, released (high).
    //
    ROM_SysCtlPeripheralEnable(RST_PERIPH);
    ROM_GPIOPinWrite(RST_PORT, RST_PIN, RST_PIN);
    ROM_GPIOPinTypeGPIOOutputOD(RST_PORT, RST_PIN);
    ROM_GPIOPadConfigSet(RST_PORT, RST_PIN, GPIO_STRENGTH_2MA,
                         GPIO_PIN_TYPE_OD_WPU);

    //
    // 1 ms system tick.
    //
    ROM_SysTickPeriodSet(SYSCLK_HZ / 1000);
    ROM_IntPrioritySet(FAULT_SYSTICK, PRIO_SYSTICK);
    ROM_SysTickIntEnable();
    ROM_SysTickEnable();

    ROM_IntMasterEnable();
}
