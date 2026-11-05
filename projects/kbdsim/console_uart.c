//*****************************************************************************
//
// console_uart.c - Console on UART0 (ICDI virtual COM port on the LaunchPad).
//
// Interrupt driven with software ring buffers.  The baud rate is set with
// CON_UART_BAUD (default 115200); the ICDI bridge is the limiting factor, so
// use capture + dump rather than live streaming for busy buses.
//
//*****************************************************************************

#include "inc/hw_ints.h"
#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"
#include "driverlib/interrupt.h"
#include "driverlib/pin_map.h"
#include "driverlib/rom.h"
#include "driverlib/sysctl.h"
#include "driverlib/uart.h"
#include "board.h"
#include "console.h"

#ifndef CON_UART_BAUD
#define CON_UART_BAUD       115200
#endif

#define TX_SIZE             1024    // power of two
#define RX_SIZE             64      // power of two

static char g_pcTx[TX_SIZE];
static volatile uint32_t g_ulTxHead, g_ulTxTail;
static char g_pcRx[RX_SIZE];
static volatile uint32_t g_ulRxHead, g_ulRxTail;

//
// Move as much as fits from the ring to the hardware FIFO.
//
static void
tx_prime(void)
{
    while((g_ulTxTail != g_ulTxHead) && ROM_UARTSpaceAvail(UART0_BASE))
    {
        ROM_UARTCharPutNonBlocking(UART0_BASE,
                                   g_pcTx[g_ulTxTail & (TX_SIZE - 1)]);
        g_ulTxTail++;
    }
}

void
UART0IntHandler(void)
{
    uint32_t ulStatus;

    ulStatus = ROM_UARTIntStatus(UART0_BASE, true);
    ROM_UARTIntClear(UART0_BASE, ulStatus);

    if(ulStatus & UART_INT_TX)
    {
        tx_prime();
        if(g_ulTxTail == g_ulTxHead)
        {
            ROM_UARTIntDisable(UART0_BASE, UART_INT_TX);
        }
    }

    while(ROM_UARTCharsAvail(UART0_BASE))
    {
        char cChar = ROM_UARTCharGetNonBlocking(UART0_BASE);

        if((g_ulRxHead - g_ulRxTail) < RX_SIZE)
        {
            g_pcRx[g_ulRxHead & (RX_SIZE - 1)] = cChar;
            g_ulRxHead++;
        }
    }
}

void
con_init(void)
{
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOA);
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_UART0);
    ROM_GPIOPinConfigure(GPIO_PA0_U0RX);
    ROM_GPIOPinConfigure(GPIO_PA1_U0TX);
    ROM_GPIOPinTypeUART(GPIO_PORTA_BASE, GPIO_PIN_0 | GPIO_PIN_1);

    ROM_UARTConfigSetExpClk(UART0_BASE, SYSCLK_HZ, CON_UART_BAUD,
                            UART_CONFIG_WLEN_8 | UART_CONFIG_PAR_NONE |
                            UART_CONFIG_STOP_ONE);
    ROM_UARTFIFOLevelSet(UART0_BASE, UART_FIFO_TX4_8, UART_FIFO_RX4_8);
    ROM_UARTIntEnable(UART0_BASE, UART_INT_RX | UART_INT_RT);
    ROM_IntPrioritySet(INT_UART0, PRIO_CONSOLE);
    ROM_IntEnable(INT_UART0);
}

int
con_ready(void)
{
    //
    // There is no way to know whether a terminal is attached to the ICDI
    // port; the UART always drains, so output never blocks forever.
    //
    return(1);
}

int
con_getc(void)
{
    int iChar;

    if(g_ulRxTail == g_ulRxHead)
    {
        return(-1);
    }
    iChar = (unsigned char)g_pcRx[g_ulRxTail & (RX_SIZE - 1)];
    g_ulRxTail++;
    return(iChar);
}

//
// Kick the transmitter.  The TX interrupt only fires when the FIFO level
// drops, so an idle FIFO must be primed from here with the interrupt masked.
//
static void
tx_kick(void)
{
    ROM_IntDisable(INT_UART0);
    tx_prime();
    if(g_ulTxTail != g_ulTxHead)
    {
        ROM_UARTIntEnable(UART0_BASE, UART_INT_TX);
    }
    ROM_IntEnable(INT_UART0);
}

void
con_write(const char *pcData, uint32_t ulLen)
{
    while(ulLen)
    {
        if((g_ulTxHead - g_ulTxTail) < TX_SIZE)
        {
            g_pcTx[g_ulTxHead & (TX_SIZE - 1)] = *pcData++;
            g_ulTxHead++;
            ulLen--;
        }
        else
        {
            tx_kick();
        }
    }
    tx_kick();
}
