//*****************************************************************************
//
// sniff_spi.c - Passive SPI sniffer: two SSI slaves + uDMA.
//
// Same idea as the Bus Pirate SPI sniffer: both SSI ports run as receive-only
// slaves on the same SCLK and CS; SSI0 receives MOSI, SSI2 receives MISO.
// The uDMA moves both RX FIFOs into the capture memory in ping-pong mode, so
// the CPU is not involved per byte.  Slave mode works up to SYSCLK/12
// (6.67 MHz SCLK at 80 MHz).
//
// Byte i of the MOSI buffer pairs with byte i of the MISO buffer.  Frame
// boundaries come from a third pin (PC4) that also sees CS: on each CS
// release the current DMA write position is recorded.  Without the CS
// monitor the data is still captured, only without [ ] framing.
//
// SPI mode note: in SPH=0 modes (0 and 2) the SSI slave needs CS to toggle
// between bytes, which most devices do not do.  Because a sniffer only
// receives, mode 0 can be captured as mode 3 and mode 2 as mode 1: the
// sampling edge is the same (rising for 0/3, falling for 1/2).  This is
// enabled by default ("set sph1 1"); use "set sph1 0" for the literal mode.
//
// Capture memory layout:
//   [0      .. 8K)   MOSI bytes
//   [8K     .. 16K)  MISO bytes
//   [16K    .. 18K)  frame boundaries, 16-bit byte positions (1024 frames)
//
//*****************************************************************************

#include "inc/hw_gpio.h"
#include "inc/hw_ints.h"
#include "inc/hw_memmap.h"
#include "inc/hw_ssi.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"
#include "driverlib/interrupt.h"
#include "driverlib/pin_map.h"
#include "driverlib/rom.h"
#include "driverlib/ssi.h"
#include "driverlib/sysctl.h"
#include "driverlib/udma.h"
#include "board.h"
#include "out.h"
#include "sniffer.h"

#define BLK_SIZE        1024                    // max uDMA transfer
#define NUM_BLKS        8
#define BUF_SIZE        (BLK_SIZE * NUM_BLKS)   // per direction
#define BUF_MASK        (BUF_SIZE - 1)
#define BND_SIZE        1024                    // frame boundaries
#define BND_MASK        (BND_SIZE - 1)

static uint8_t * const g_pucMosi = g_pucCapMem;
static uint8_t * const g_pucMiso = g_pucCapMem + BUF_SIZE;
static uint16_t * const g_pusBnd = (uint16_t *)(g_pucCapMem + 2 * BUF_SIZE);

//
// uDMA control table, must be 1024 byte aligned.
//
static tDMAControlTable g_psDMATable[64] __attribute__((aligned(1024)));

//
// One receive channel (MOSI or MISO).
//
typedef struct
{
    uint32_t ulSSIBase;
    uint32_t ulDMAChan;
    uint8_t *pucBuf;
    volatile uint32_t ulDone;       // blocks completed
    volatile uint32_t ulNext;       // next block to arm
    volatile uint8_t pbArmed[2];    // primary / alternate structure armed
}
spi_chan_t;

static spi_chan_t g_psChan[2] =
{
    { SSI0_BASE, UDMA_CHANNEL_SSI0RX, 0 },
    { SSI2_BASE, 12, 0 },           // channel 12, SSI2RX (encoding 2)
};

#define CH_MOSI         (&g_psChan[0])
#define CH_MISO         (&g_psChan[1])

//
// Settings.
//
static uint32_t g_ulMode;           // bus SPI mode 0..3
static int g_bSph1 = 1;             // capture SPH=0 modes with SPH=1

//
// Capture state.
//
static int g_bLive;
static volatile int g_bRunning;
static volatile int g_bOverflow;
static volatile uint32_t g_ulBndWr;     // boundaries written
static volatile uint32_t g_ulLastBnd;   // position of the last boundary

//
// Reader state (main loop only).
//
static uint32_t g_ulRd;                 // next byte to read
static volatile uint32_t g_ulBndRd;     // next boundary to read
static int g_bInFrame;

//*****************************************************************************
//
// DMA handling.
//
//*****************************************************************************
static void
chan_arm(spi_chan_t *psChan, uint32_t ulSel)
{
    uint32_t ulBlk = psChan->ulNext++;

    ROM_uDMAChannelTransferSet(psChan->ulDMAChan | ulSel, UDMA_MODE_PINGPONG,
                               (void *)(psChan->ulSSIBase + SSI_O_DR),
                               psChan->pucBuf +
                               (ulBlk % NUM_BLKS) * BLK_SIZE,
                               BLK_SIZE);
    psChan->pbArmed[ulSel == UDMA_ALT_SELECT] = 1;
}

//
// Retire finished blocks and re-arm their structures.  Block k always uses
// the primary structure when k is even, the alternate one when k is odd.
//
static void
chan_service(spi_chan_t *psChan)
{
    for(;;)
    {
        uint32_t ulIdx = psChan->ulDone & 1;
        uint32_t ulSel = ulIdx ? UDMA_ALT_SELECT : UDMA_PRI_SELECT;

        if(!psChan->pbArmed[ulIdx] ||
           (ROM_uDMAChannelModeGet(psChan->ulDMAChan | ulSel) !=
            UDMA_MODE_STOP))
        {
            break;
        }
        psChan->pbArmed[ulIdx] = 0;
        psChan->ulDone++;

        if(g_bLive || (psChan->ulNext < NUM_BLKS))
        {
            chan_arm(psChan, ulSel);
        }
    }

    if(g_bLive && !ROM_uDMAChannelIsEnabled(psChan->ulDMAChan))
    {
        //
        // Both halves ran out before we got here: data was lost.
        //
        g_bOverflow = 1;
        ROM_uDMAChannelEnable(psChan->ulDMAChan);
    }
}

//
// Bytes received so far on a channel.  Must be called with interrupts off.
//
static uint32_t
chan_pos(spi_chan_t *psChan)
{
    uint32_t ulDone = psChan->ulDone;
    uint32_t ulIdx = ulDone & 1;
    uint32_t ulSel = ulIdx ? UDMA_ALT_SELECT : UDMA_PRI_SELECT;

    if(!psChan->pbArmed[ulIdx])
    {
        return(ulDone * BLK_SIZE);
    }
    return(ulDone * BLK_SIZE + BLK_SIZE -
           ROM_uDMAChannelSizeGet(psChan->ulDMAChan | ulSel));
}

//
// Bytes available on both channels.
//
static uint32_t
spi_pos(void)
{
    uint32_t ulMosi, ulMiso;
    int bMasked = ROM_IntMasterDisable();

    ulMosi = chan_pos(CH_MOSI);
    ulMiso = chan_pos(CH_MISO);
    if(!bMasked)
    {
        ROM_IntMasterEnable();
    }
    return((ulMosi < ulMiso) ? ulMosi : ulMiso);
}

static void
spi_halt(void)
{
    HWREG(SPI_CS_PORT + GPIO_O_IM) &= ~SPI_CS_PIN;
    ROM_SSIDMADisable(SSI0_BASE, SSI_DMA_RX);
    ROM_SSIDMADisable(SSI2_BASE, SSI_DMA_RX);
    ROM_uDMAChannelDisable(CH_MOSI->ulDMAChan);
    ROM_uDMAChannelDisable(CH_MISO->ulDMAChan);
    g_bRunning = 0;
}

static void
spi_dma_irq(spi_chan_t *psChan)
{
    chan_service(psChan);

    //
    // Capture mode: each channel stops by itself after its last block.  Wait
    // for both, the other one may still be moving its last byte.
    //
    if(!g_bLive && (CH_MOSI->ulDone >= NUM_BLKS) &&
       (CH_MISO->ulDone >= NUM_BLKS))
    {
        spi_halt();
    }
}

void
SSI0IntHandler(void)
{
    ROM_SSIIntClear(SSI0_BASE, ROM_SSIIntStatus(SSI0_BASE, true));
    spi_dma_irq(CH_MOSI);
}

void
SSI2IntHandler(void)
{
    ROM_SSIIntClear(SSI2_BASE, ROM_SSIIntStatus(SSI2_BASE, true));
    spi_dma_irq(CH_MISO);
}

void
uDMAErrorIntHandler(void)
{
    if(ROM_uDMAErrorStatusGet())
    {
        ROM_uDMAErrorStatusClear();
        g_bOverflow = 1;
    }
}

//
// CS released: record where the frame ended.
//
void
GPIOPortCIntHandler(void)
{
    uint32_t ulPos, ulWait;

    HWREG(SPI_CS_PORT + GPIO_O_ICR) = SPI_CS_PIN;
    if(!g_bRunning)
    {
        return;                     // late edge after the capture stopped
    }

    //
    // Let the uDMA drain the last byte(s) from the RX FIFOs.
    //
    for(ulWait = 0; ulWait < 100; ulWait++)
    {
        if(!(HWREG(SSI0_BASE + SSI_O_SR) & SSI_SR_RNE) &&
           !(HWREG(SSI2_BASE + SSI_O_SR) & SSI_SR_RNE))
        {
            break;
        }
    }

    ulPos = spi_pos();
    if(ulPos == g_ulLastBnd)
    {
        return;                     // empty frame
    }

    if((g_ulBndWr - g_ulBndRd) >= BND_SIZE)
    {
        if(g_bLive)
        {
            g_bOverflow = 1;
        }
        else
        {
            spi_halt();             // capture mode: frame table full
        }
        return;
    }
    g_pusBnd[g_ulBndWr & BND_MASK] = (uint16_t)ulPos;
    g_ulBndWr++;
    g_ulLastBnd = ulPos;
}

//*****************************************************************************
//
// sniffer_t implementation.
//
//*****************************************************************************
static void
spi_select(void)
{
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOA);
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOB);
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOD);
    ROM_SysCtlPeripheralEnable(SPI_CS_PERIPH);
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_SSI0);
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_SSI2);
    ROM_SysCtlPeripheralEnable(SYSCTL_PERIPH_UDMA);
    SysCtlGPIOAHBEnable(SPI_CS_PERIPH);

    //
    // SSI0: CLK, FSS, RX(=MOSI).  SSI2: CLK, FSS, RX(=MISO).  The TX pins
    // are not muxed, so the sniffer can never drive the bus.
    //
    ROM_GPIOPinConfigure(GPIO_PA2_SSI0CLK);
    ROM_GPIOPinConfigure(GPIO_PA3_SSI0FSS);
    ROM_GPIOPinConfigure(GPIO_PA4_SSI0RX);
    ROM_GPIOPinTypeSSI(GPIO_PORTA_BASE, GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4);
    ROM_GPIOPinConfigure(GPIO_PB4_SSI2CLK);
    ROM_GPIOPinConfigure(GPIO_PB5_SSI2FSS);
    ROM_GPIOPinConfigure(GPIO_PB6_SSI2RX);
    ROM_GPIOPinTypeSSI(GPIO_PORTB_BASE, GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6);

    //
    // PD0 is tied to PB6 on the LaunchPad: keep it a high impedance input.
    //
    ROM_GPIOPinTypeGPIOInput(GPIO_PORTD_BASE, GPIO_PIN_0);

    //
    // CS monitor, interrupt on release.
    //
    GPIOPinTypeGPIOInput(SPI_CS_PORT, SPI_CS_PIN);
    GPIOIntTypeSet(SPI_CS_PORT, SPI_CS_PIN, GPIO_RISING_EDGE);
    HWREG(SPI_CS_PORT + GPIO_O_IM) &= ~SPI_CS_PIN;
    ROM_IntPrioritySet(SPI_CS_INT, PRIO_SPI_CS);
    ROM_IntEnable(SPI_CS_INT);

    //
    // uDMA.  Channel 10 defaults to SSI0RX; channel 12 must be assigned.
    //
    ROM_uDMAEnable();
    ROM_uDMAControlBaseSet(g_psDMATable);
    uDMAChannelAssign(UDMA_CH10_SSI0RX);
    uDMAChannelAssign(UDMA_CH12_SSI2RX);
    CH_MOSI->pucBuf = g_pucMosi;
    CH_MISO->pucBuf = g_pucMiso;

    ROM_IntPrioritySet(INT_SSI0, PRIO_SPI_DMA);
    ROM_IntPrioritySet(INT_SSI2, PRIO_SPI_DMA);
    ROM_IntPrioritySet(INT_UDMAERR, PRIO_SPI_DMA);
    ROM_IntEnable(INT_SSI0);
    ROM_IntEnable(INT_SSI2);
    ROM_IntEnable(INT_UDMAERR);
}

static void
spi_deselect(void)
{
    spi_halt();
    ROM_SSIDisable(SSI0_BASE);
    ROM_SSIDisable(SSI2_BASE);
    ROM_IntDisable(INT_SSI0);
    ROM_IntDisable(INT_SSI2);
    ROM_IntDisable(SPI_CS_INT);

    //
    // Return the pins to plain inputs.
    //
    ROM_GPIOPinTypeGPIOInput(GPIO_PORTA_BASE,
                             GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4);
    ROM_GPIOPinTypeGPIOInput(GPIO_PORTB_BASE,
                             GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6);
}

//
// SSI frame format for the selected bus mode.
//
static uint32_t
spi_protocol(void)
{
    static const uint32_t pulLiteral[4] =
    {
        SSI_FRF_MOTO_MODE_0, SSI_FRF_MOTO_MODE_1,
        SSI_FRF_MOTO_MODE_2, SSI_FRF_MOTO_MODE_3
    };
    static const uint32_t pulSph1[4] =
    {
        SSI_FRF_MOTO_MODE_3, SSI_FRF_MOTO_MODE_1,
        SSI_FRF_MOTO_MODE_1, SSI_FRF_MOTO_MODE_3
    };

    return(g_bSph1 ? pulSph1[g_ulMode] : pulLiteral[g_ulMode]);
}

static void
chan_start(spi_chan_t *psChan)
{
    uint32_t ulData;

    ROM_SSIDisable(psChan->ulSSIBase);
    ROM_SSIConfigSetExpClk(psChan->ulSSIBase, SYSCLK_HZ, spi_protocol(),
                           SSI_MODE_SLAVE_OD, SYSCLK_HZ / 12, 8);
    ROM_SSIEnable(psChan->ulSSIBase);
    while(ROM_SSIDataGetNonBlocking(psChan->ulSSIBase, &ulData))
    {
    }

    psChan->ulDone = 0;
    psChan->ulNext = 0;
    psChan->pbArmed[0] = 0;
    psChan->pbArmed[1] = 0;

    ROM_uDMAChannelAttributeDisable(psChan->ulDMAChan,
                                    UDMA_ATTR_ALTSELECT | UDMA_ATTR_USEBURST |
                                    UDMA_ATTR_REQMASK);
    ROM_uDMAChannelAttributeEnable(psChan->ulDMAChan, UDMA_ATTR_HIGH_PRIORITY);
    ROM_uDMAChannelControlSet(psChan->ulDMAChan | UDMA_PRI_SELECT,
                              UDMA_SIZE_8 | UDMA_SRC_INC_NONE |
                              UDMA_DST_INC_8 | UDMA_ARB_4);
    ROM_uDMAChannelControlSet(psChan->ulDMAChan | UDMA_ALT_SELECT,
                              UDMA_SIZE_8 | UDMA_SRC_INC_NONE |
                              UDMA_DST_INC_8 | UDMA_ARB_4);
    chan_arm(psChan, UDMA_PRI_SELECT);
    chan_arm(psChan, UDMA_ALT_SELECT);
    ROM_uDMAChannelEnable(psChan->ulDMAChan);
}

static void
spi_start(int bLive)
{
    uint32_t ulT0;

    spi_halt();

    g_bLive = bLive;
    g_bOverflow = 0;
    g_ulBndWr = 0;
    g_ulLastBnd = 0;
    g_ulRd = 0;
    g_ulBndRd = 0;
    g_bInFrame = 0;

    //
    // Try to start between frames so the first byte is aligned.
    //
    ulT0 = board_millis();
    while(!(HWREG(SPI_CS_PORT + GPIO_O_DATA + (SPI_CS_PIN << 2))) &&
          ((board_millis() - ulT0) < 100))
    {
    }

    chan_start(CH_MOSI);
    chan_start(CH_MISO);

    g_bRunning = 1;
    HWREG(SPI_CS_PORT + GPIO_O_ICR) = SPI_CS_PIN;
    HWREG(SPI_CS_PORT + GPIO_O_IM) |= SPI_CS_PIN;
    ROM_SSIDMAEnable(SSI0_BASE, SSI_DMA_RX);
    ROM_SSIDMAEnable(SSI2_BASE, SSI_DMA_RX);
}

static void
spi_stop(void)
{
    spi_halt();
}

static int
spi_running(void)
{
    return(g_bRunning);
}

static void
spi_rewind(void)
{
    uint32_t ulPos = spi_pos();
    uint32_t ulBndWr = g_ulBndWr;

    g_ulRd = (ulPos > BUF_SIZE) ? (ulPos - BUF_SIZE) : 0;
    g_ulBndRd = (ulBndWr > BND_SIZE) ? (ulBndWr - BND_SIZE) : 0;
    g_bInFrame = 0;
}

//
// Absolute position of the next unread boundary.  Boundaries are stored as
// 16-bit positions; they are never more than BUF_SIZE ahead of the reader.
//
static uint32_t
bnd_pos(void)
{
    uint16_t usPos = g_pusBnd[g_ulBndRd & BND_MASK];

    return(g_ulRd + (uint16_t)(usPos - (uint16_t)g_ulRd));
}

static int
spi_read(spy_event_t *psEvent)
{
    uint32_t ulAvail = spi_pos();
    uint32_t ulLimit;

    //
    // While live capture runs, keep a block of margin: the uDMA may already
    // be writing the block after the current one.
    //
    ulLimit = (g_bLive && g_bRunning) ? (BUF_SIZE - BLK_SIZE) : BUF_SIZE;

    if(g_bOverflow || ((ulAvail - g_ulRd) > ulLimit))
    {
        //
        // The writer lapped us: drop everything and resync.
        //
        g_bOverflow = 0;
        g_ulRd = ulAvail;
        g_ulBndRd = g_ulBndWr;
        g_bInFrame = 0;
        psEvent->ucType = EV_OVERFLOW;
        return(1);
    }

    //
    // A boundary at the read position closes the current frame.
    //
    while((g_ulBndRd != g_ulBndWr) && (bnd_pos() == g_ulRd))
    {
        g_ulBndRd++;
        if(g_bInFrame)
        {
            g_bInFrame = 0;
            psEvent->ucType = EV_STOP;
            return(1);
        }
    }

    if(g_ulRd == ulAvail)
    {
        return(0);
    }

    if(!g_bInFrame)
    {
        g_bInFrame = 1;
        psEvent->ucType = EV_START;
        return(1);
    }

    psEvent->ucType = EV_DATA;
    psEvent->ucFlags = EVF_DUPLEX;
    psEvent->ucData = g_pucMosi[g_ulRd & BUF_MASK];
    psEvent->ucData2 = g_pucMiso[g_ulRd & BUF_MASK];
    g_ulRd++;
    return(1);
}

static uint32_t
spi_count(void)
{
    return(spi_pos());
}

static uint32_t
spi_capacity(void)
{
    return(BUF_SIZE);
}

static int
spi_set(const char *pcKey, const char *pcValue)
{
    uint32_t ulValue;

    if(!pcValue || (pcValue[0] < '0') || (pcValue[0] > '9') || pcValue[1])
    {
        return(-1);
    }
    ulValue = pcValue[0] - '0';

    if((pcKey[0] == 'm') && (ulValue <= 3))         // "mode"
    {
        g_ulMode = ulValue;
        return(0);
    }
    if((pcKey[0] == 's') && (ulValue <= 1))         // "sph1"
    {
        g_bSph1 = ulValue;
        return(0);
    }
    return(-1);
}

static void
spi_info(void)
{
    out_str("spi: mode ");
    out_dec(g_ulMode);
    out_str(g_bSph1 ? " (sampled as SPH=1)" : " (literal)");
    out_str(", max SCLK 6.67 MHz, bytes ");
    out_dec(BUF_SIZE);
    out_str(", frames ");
    out_dec(BND_SIZE);
    out_nl();
    out_str("  SCLK=PA2+PB4  CS=PA3+PB5+PC4  MOSI=PA4  MISO=PB6");
    out_nl();
}

const sniffer_t g_sSPISniffer =
{
    "spi",
    spi_select,
    spi_deselect,
    spi_start,
    spi_stop,
    spi_running,
    spi_rewind,
    spi_read,
    spi_count,
    spi_capacity,
    spi_set,
    spi_info
};
