//*****************************************************************************
//
// spy.c - Application controller: owns the active sniffer and capture state.
//
//*****************************************************************************

#include <string.h>

#include "board.h"
#include "cli.h"
#include "console.h"
#include "format.h"
#include "out.h"
#include "sniffer.h"
#include "spy.h"

#define ST_IDLE         0
#define ST_LIVE         1
#define ST_CAPTURE      2

static const sniffer_t * const g_ppsSniffers[] =
{
    &g_sI2CSniffer,
    &g_sSPISniffer,
};

#define NUM_SNIFFERS    (sizeof(g_ppsSniffers) / sizeof(g_ppsSniffers[0]))

uint8_t g_pucCapMem[CAPMEM_SIZE];

static const sniffer_t *g_psBus;
static int g_iState;
static uint32_t g_ulOverflows;

static void
spy_leds(void)
{
    board_led(LED_GREEN, g_iState != ST_IDLE);
    if(g_iState != ST_IDLE)
    {
        board_led(LED_RED, 0);
    }
}

void
spy_init(void)
{
    g_psBus = g_ppsSniffers[0];
    g_psBus->pfnSelect();
    g_iState = ST_IDLE;
    spy_leds();
}

int
spy_select(const char *pcBus)
{
    uint32_t ulIdx;

    for(ulIdx = 0; ulIdx < NUM_SNIFFERS; ulIdx++)
    {
        if(!strcmp(pcBus, g_ppsSniffers[ulIdx]->pcName))
        {
            spy_stop();
            g_psBus->pfnDeselect();
            g_psBus = g_ppsSniffers[ulIdx];
            g_psBus->pfnSelect();
            return(0);
        }
    }
    return(-1);
}

int
spy_set(const char *pcKey, const char *pcValue)
{
    if(g_iState != ST_IDLE)
    {
        return(-1);
    }
    return(g_psBus->pfnSet ? g_psBus->pfnSet(pcKey, pcValue) : -1);
}

int
spy_is_live(void)
{
    return(g_iState == ST_LIVE);
}

void
spy_live(void)
{
    spy_stop();
    g_ulOverflows = 0;
    fmt_reset();
    g_psBus->pfnStart(1);
    g_iState = ST_LIVE;
    spy_leds();
}

void
spy_capture(void)
{
    spy_stop();
    g_ulOverflows = 0;
    g_psBus->pfnStart(0);
    g_iState = ST_CAPTURE;
    spy_leds();
}

void
spy_stop(void)
{
    if(g_iState == ST_IDLE)
    {
        return;
    }
    g_psBus->pfnStop();

    if(g_iState == ST_LIVE)
    {
        //
        // Print whatever was still buffered.
        //
        spy_event_t sEvent;

        while(g_psBus->pfnRead(&sEvent))
        {
            fmt_event(&sEvent);
        }
        fmt_end();
        out_str("#END");
        out_nl();
    }
    g_iState = ST_IDLE;
    spy_leds();
}

void
spy_dump(void)
{
    spy_event_t sEvent;
    uint32_t ulCount = 0;

    if(g_iState == ST_LIVE)
    {
        return;
    }
    if(g_iState == ST_CAPTURE)
    {
        spy_stop();
    }

    fmt_reset();
    g_psBus->pfnRewind();
    while(g_psBus->pfnRead(&sEvent))
    {
        fmt_event(&sEvent);

        //
        // Any key aborts a long dump.
        //
        if(!(++ulCount & 0xFF) && (con_getc() >= 0))
        {
            fmt_end();
            out_str("(aborted)");
            out_nl();
            break;
        }
    }
    fmt_end();
    out_str("#END");
    out_nl();
}

void
spy_status(void)
{
    static const char * const ppcState[] = { "idle", "live", "capture" };

    out_str("bus=");
    out_str(g_psBus->pcName);
    out_str(" state=");
    out_str(ppcState[g_iState]);
    out_str(" count=");
    out_dec(g_psBus->pfnCount());
    out_str(" capacity=");
    out_dec(g_psBus->pfnCapacity());
    out_str(" overflows=");
    out_dec(g_ulOverflows);
    out_nl();
}

void
spy_info(void)
{
    if(g_psBus->pfnInfo)
    {
        g_psBus->pfnInfo();
    }
}

//
// Called from the main loop.
//
void
spy_poll(void)
{
    spy_event_t sEvent;
    uint32_t ulCount;

    if(g_iState == ST_LIVE)
    {
        //
        // Stream a batch, then give the CLI a chance to see a key press.
        //
        for(ulCount = 0; ulCount < 64; ulCount++)
        {
            if(!g_psBus->pfnRead(&sEvent))
            {
                break;
            }
            if(sEvent.ucType == EV_OVERFLOW)
            {
                g_ulOverflows++;
                board_led(LED_RED, 1);
            }
            fmt_event(&sEvent);
        }
        out_flush();
    }
    else if((g_iState == ST_CAPTURE) && !g_psBus->pfnRunning())
    {
        //
        // The sniffer stopped by itself: buffer full.
        //
        g_iState = ST_IDLE;
        spy_leds();
        out_nl();
        out_str("capture full, ");
        out_dec(g_psBus->pfnCount());
        out_str(" captured");
        out_nl();
        cli_prompt();
    }
}
