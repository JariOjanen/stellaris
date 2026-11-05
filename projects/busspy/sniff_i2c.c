//*****************************************************************************
//
// sniff_i2c.c - Passive I2C sniffer using GPIO edge interrupts.
//
// The LM4F I2C peripheral cannot listen to traffic for other addresses, so
// the bus is decoded in software (same approach as the Bus Pirate v3 sniffer):
//
//   SCL rising edge             sample one bit from SDA
//   SDA edge while SCL is high  falling = START, rising = STOP
//
// Both pins sit on one port so a single, highest-priority interrupt sees
// both.  At 100 kHz an SCL period is 800 CPU cycles, plenty for this handler.
// Faster buses (400 kHz) may work but are not guaranteed.
//
// Decoded events are stored as 16-bit words in the capture memory:
//   bits 0-7 data, bit 8 NACK, bits 12-13 event type.
//
//*****************************************************************************

#include "inc/hw_gpio.h"
#include "inc/hw_ints.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"
#include "driverlib/interrupt.h"
#include "driverlib/rom.h"
#include "driverlib/sysctl.h"
#include "board.h"
#include "out.h"
#include "sniffer.h"

#define RING_SIZE       8192            // events, power of two
#define RING_MASK       (RING_SIZE - 1)

#define W_NACK          0x0100
#define W_TYPE_SHIFT    12

static uint16_t * const g_pusRing = (uint16_t *)g_pucCapMem;

//
// Producer (ISR) and consumer (main loop) state.
//
static volatile uint32_t g_ulWr;        // events written (free running)
static volatile uint32_t g_ulRd;        // events read (free running)
static volatile int g_bRunning;
static volatile int g_bOverflow;
static int g_bLive;

//
// Bit decoder state, ISR only.
//
static int g_bInFrame;                  // seen START, not yet STOP
static uint32_t g_ulBits;               // bits shifted in so far
static uint32_t g_ulShift;

//
// Shorthand for direct register access in the interrupt handler.
//
#define PORT_REG(off)   HWREG(I2C_SNIFF_PORT + (off))
#define PINS            (I2C_SNIFF_SCL | I2C_SNIFF_SDA)
#define PORT_PINS()     HWREG(I2C_SNIFF_PORT + GPIO_O_DATA + (PINS << 2))

static void
i2c_irq_off(void)
{
    PORT_REG(GPIO_O_IM) &= ~PINS;
}

static void
push(uint32_t ulWord)
{
    uint32_t ulWr = g_ulWr;

    if(!g_bLive)
    {
        //
        // Capture mode: never wrap.  Stop when full.
        //
        if(ulWr >= RING_SIZE)
        {
            i2c_irq_off();
            g_bRunning = 0;
            return;
        }
    }
    else if((ulWr - g_ulRd) >= RING_SIZE)
    {
        g_bOverflow = 1;
        return;
    }

    g_pusRing[ulWr & RING_MASK] = ulWord;
    g_ulWr = ulWr + 1;
}

void
GPIOPortEIntHandler(void)
{
    uint32_t ulMis, ulPins;

    //
    // Read the edge flags, then the pin levels, then the flags again.  If
    // SCL rose in between, an SDA edge we saw was a normal data change made
    // while SCL was low, not a START/STOP.
    //
    ulMis = PORT_REG(GPIO_O_MIS);
    PORT_REG(GPIO_O_ICR) = ulMis;
    ulPins = PORT_PINS();
    ulMis |= PORT_REG(GPIO_O_MIS);

    if(ulMis & I2C_SNIFF_SCL)
    {
        PORT_REG(GPIO_O_ICR) = I2C_SNIFF_SCL;

        //
        // SCL is high now and SDA is stable until it falls again.
        //
        ulPins = PORT_PINS();

        if(g_bInFrame)
        {
            g_ulShift = (g_ulShift << 1) | ((ulPins & I2C_SNIFF_SDA) ? 1 : 0);
            if(++g_ulBits == 9)
            {
                //
                // 8 data bits + ACK bit (0 = ACK).
                //
                push((EV_DATA << W_TYPE_SHIFT) | ((g_ulShift >> 1) & 0xFF) |
                     ((g_ulShift & 1) ? W_NACK : 0));
                g_ulBits = 0;
                g_ulShift = 0;
            }
        }
    }
    else if((ulMis & I2C_SNIFF_SDA) && (ulPins & I2C_SNIFF_SCL))
    {
        g_ulBits = 0;
        g_ulShift = 0;
        if(ulPins & I2C_SNIFF_SDA)
        {
            if(g_bInFrame)
            {
                push(EV_STOP << W_TYPE_SHIFT);
            }
            g_bInFrame = 0;
        }
        else
        {
            push(EV_START << W_TYPE_SHIFT);
            g_bInFrame = 1;
        }
    }
}

//*****************************************************************************
//
// sniffer_t implementation.
//
//*****************************************************************************
static void
i2c_select(void)
{
    ROM_SysCtlPeripheralEnable(I2C_SNIFF_PERIPH);
    SysCtlGPIOAHBEnable(I2C_SNIFF_PERIPH);

    //
    // Inputs, no pulls: the bus has its own pull-ups and must not be loaded.
    //
    GPIOPinTypeGPIOInput(I2C_SNIFF_PORT, PINS);
    GPIOPadConfigSet(I2C_SNIFF_PORT, PINS, GPIO_STRENGTH_2MA,
                     GPIO_PIN_TYPE_STD);
    GPIOIntTypeSet(I2C_SNIFF_PORT, I2C_SNIFF_SCL, GPIO_RISING_EDGE);
    GPIOIntTypeSet(I2C_SNIFF_PORT, I2C_SNIFF_SDA, GPIO_BOTH_EDGES);
    i2c_irq_off();

    ROM_IntPrioritySet(I2C_SNIFF_INT, PRIO_I2C_SNIFF);
    ROM_IntEnable(I2C_SNIFF_INT);
}

static void
i2c_deselect(void)
{
    i2c_irq_off();
    ROM_IntDisable(I2C_SNIFF_INT);
    g_bRunning = 0;
}

static void
i2c_start(int bLive)
{
    i2c_irq_off();

    g_bLive = bLive;
    g_ulWr = 0;
    g_ulRd = 0;
    g_bOverflow = 0;
    g_bInFrame = 0;
    g_ulBits = 0;
    g_ulShift = 0;
    g_bRunning = 1;

    PORT_REG(GPIO_O_ICR) = PINS;
    PORT_REG(GPIO_O_IM) |= PINS;
}

static void
i2c_stop(void)
{
    i2c_irq_off();
    g_bRunning = 0;
}

static int
i2c_running(void)
{
    return(g_bRunning);
}

static void
i2c_rewind(void)
{
    uint32_t ulWr = g_ulWr;

    g_ulRd = (ulWr > RING_SIZE) ? (ulWr - RING_SIZE) : 0;
}

static int
i2c_read(spy_event_t *psEvent)
{
    uint32_t ulRd = g_ulRd;
    uint16_t usWord;

    if(g_bOverflow)
    {
        g_bOverflow = 0;
        psEvent->ucType = EV_OVERFLOW;
        return(1);
    }

    if(ulRd == g_ulWr)
    {
        return(0);
    }

    usWord = g_pusRing[ulRd & RING_MASK];
    g_ulRd = ulRd + 1;

    psEvent->ucType = usWord >> W_TYPE_SHIFT;
    psEvent->ucFlags = (usWord & W_NACK) ? EVF_NACK : 0;
    psEvent->ucData = usWord & 0xFF;
    psEvent->ucData2 = 0;
    return(1);
}

static uint32_t
i2c_count(void)
{
    return(g_ulWr);
}

static uint32_t
i2c_capacity(void)
{
    return(RING_SIZE);
}

static void
i2c_info(void)
{
    out_str("i2c: SCL=PE4 SDA=PE5 (GND common), events ");
    out_dec(RING_SIZE);
    out_nl();
}

const sniffer_t g_sI2CSniffer =
{
    "i2c",
    i2c_select,
    i2c_deselect,
    i2c_start,
    i2c_stop,
    i2c_running,
    i2c_rewind,
    i2c_read,
    i2c_count,
    i2c_capacity,
    0,
    i2c_info
};
