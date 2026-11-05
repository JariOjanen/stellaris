//*****************************************************************************
//
// format.c - Turn sniffer events into Bus Pirate style text.
//
//*****************************************************************************

#include "format.h"
#include "out.h"

static uint32_t g_ulOnLine;     // bytes on the current line
static int g_bAfterData;        // last item was a data byte (needs a space)

void
fmt_reset(void)
{
    g_ulOnLine = 0;
    g_bAfterData = 0;
}

static void
fmt_newline(void)
{
    out_nl();
    g_ulOnLine = 0;
    g_bAfterData = 0;
}

void
fmt_event(const spy_event_t *psEvent)
{
    switch(psEvent->ucType)
    {
        case EV_START:
            out_char('[');
            g_bAfterData = 0;
            break;

        case EV_STOP:
            out_char(']');
            fmt_newline();
            break;

        case EV_DATA:
            if(g_ulOnLine == FMT_PER_LINE)
            {
                fmt_newline();
            }
            if(g_bAfterData)
            {
                out_char(' ');
            }
            out_hex8(psEvent->ucData);
            if(psEvent->ucFlags & EVF_DUPLEX)
            {
                out_char('(');
                out_hex8(psEvent->ucData2);
                out_char(')');
            }
            else
            {
                out_char((psEvent->ucFlags & EVF_NACK) ? '-' : '+');
            }
            g_ulOnLine++;
            g_bAfterData = 1;
            break;

        case EV_OVERFLOW:
            if(g_ulOnLine || g_bAfterData)
            {
                out_nl();
            }
            out_str("!OVERFLOW");
            fmt_newline();
            break;
    }
}

void
fmt_end(void)
{
    if(g_ulOnLine || g_bAfterData)
    {
        fmt_newline();
    }
}
