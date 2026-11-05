//*****************************************************************************
//
// out.c - Small, printf-free text output helpers on top of the console.
//
//*****************************************************************************

#include "console.h"
#include "out.h"

#define OUT_BUF_SIZE    64

static char g_pcOut[OUT_BUF_SIZE];
static uint32_t g_ulOutLen;

static const char g_pcHex[] = "0123456789ABCDEF";

void
out_flush(void)
{
    if(g_ulOutLen)
    {
        con_write(g_pcOut, g_ulOutLen);
        g_ulOutLen = 0;
    }
}

void
out_char(char cChar)
{
    if(g_ulOutLen == OUT_BUF_SIZE)
    {
        out_flush();
    }
    g_pcOut[g_ulOutLen++] = cChar;
}

void
out_str(const char *pcStr)
{
    while(*pcStr)
    {
        out_char(*pcStr++);
    }
}

void
out_hex8(uint8_t ucValue)
{
    out_char('0');
    out_char('x');
    out_char(g_pcHex[ucValue >> 4]);
    out_char(g_pcHex[ucValue & 0xF]);
}

void
out_dec(uint32_t ulValue)
{
    char pcBuf[10];
    int iLen = 0;

    do
    {
        pcBuf[iLen++] = '0' + (ulValue % 10);
        ulValue /= 10;
    }
    while(ulValue);

    while(iLen)
    {
        out_char(pcBuf[--iLen]);
    }
}

void
out_nl(void)
{
    out_char('\r');
    out_char('\n');
}
