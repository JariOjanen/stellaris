//*****************************************************************************
//
// cli.c - Line based command interpreter on the console.
//
// Works with any terminal (screen, minicom, picocom) as well as with the
// host/busspy.py client.  The prompt is "> "; replies end with a new prompt.
// While streaming live, any received key stops the capture.
//
//*****************************************************************************

#include <string.h>

#include "cli.h"
#include "console.h"
#include "out.h"
#include "spy.h"

#define LINE_SIZE       64
#define MAX_ARGS        4

static char g_pcLine[LINE_SIZE];
static uint32_t g_ulLen;

typedef struct
{
    const char *pcName;
    void (*pfnCmd)(int argc, char **argv);
    const char *pcHelp;
}
cli_cmd_t;

static void cmd_help(int argc, char **argv);

static void
cmd_bus(int argc, char **argv)
{
    if((argc != 2) || spy_select(argv[1]))
    {
        out_str("usage: bus i2c|spi");
        out_nl();
        return;
    }
    spy_info();
}

static void
cmd_set(int argc, char **argv)
{
    if((argc != 3) || spy_set(argv[1], argv[2]))
    {
        out_str("bad setting (stop capture first; spi: mode 0-3, sph1 0|1)");
        out_nl();
        return;
    }
    spy_info();
}

static void
cmd_info(int argc, char **argv)
{
    spy_info();
}

static void
cmd_live(int argc, char **argv)
{
    out_str("live, press any key to stop");
    out_nl();
    spy_live();
}

static void
cmd_capture(int argc, char **argv)
{
    spy_capture();
    out_str("capturing, use stop / dump");
    out_nl();
}

static void
cmd_stop(int argc, char **argv)
{
    spy_stop();
    spy_status();
}

static void
cmd_dump(int argc, char **argv)
{
    spy_dump();
}

static void
cmd_status(int argc, char **argv)
{
    spy_status();
}

static const cli_cmd_t g_psCmds[] =
{
    { "help",    cmd_help,    "this text" },
    { "bus",     cmd_bus,     "bus i2c|spi    select the bus to sniff" },
    { "set",     cmd_set,     "set KEY VAL    bus option (spi: mode 0-3, sph1 0|1)" },
    { "info",    cmd_info,    "show settings and wiring" },
    { "live",    cmd_live,    "stream traffic as it happens (any key stops)" },
    { "capture", cmd_capture, "capture into RAM until full or stop" },
    { "stop",    cmd_stop,    "stop capturing" },
    { "dump",    cmd_dump,    "print the captured traffic" },
    { "status",  cmd_status,  "state and byte/event count" },
};

#define NUM_CMDS        (sizeof(g_psCmds) / sizeof(g_psCmds[0]))

static void
cmd_help(int argc, char **argv)
{
    uint32_t ulIdx;

    for(ulIdx = 0; ulIdx < NUM_CMDS; ulIdx++)
    {
        out_str("  ");
        out_str(g_psCmds[ulIdx].pcName);
        out_str(" - ");
        out_str(g_psCmds[ulIdx].pcHelp);
        out_nl();
    }
    out_str("I2C: [ START, ] STOP, + ACK, - NACK.  SPI: MOSI(MISO), [ ] CS");
    out_nl();
}

void
cli_prompt(void)
{
    out_str("> ");
    out_flush();
}

static void
cli_execute(void)
{
    char *ppcArgv[MAX_ARGS];
    int iArgc = 0;
    char *pcPos = g_pcLine;
    uint32_t ulIdx;

    //
    // Split on spaces.
    //
    while(*pcPos && (iArgc < MAX_ARGS))
    {
        while(*pcPos == ' ')
        {
            *pcPos++ = 0;
        }
        if(!*pcPos)
        {
            break;
        }
        ppcArgv[iArgc++] = pcPos;
        while(*pcPos && (*pcPos != ' '))
        {
            pcPos++;
        }
    }

    if(!iArgc)
    {
        return;
    }

    for(ulIdx = 0; ulIdx < NUM_CMDS; ulIdx++)
    {
        if(!strcmp(ppcArgv[0], g_psCmds[ulIdx].pcName))
        {
            g_psCmds[ulIdx].pfnCmd(iArgc, ppcArgv);
            return;
        }
    }
    out_str("unknown command, try help");
    out_nl();
}

void
cli_poll(void)
{
    int iChar;

    while((iChar = con_getc()) >= 0)
    {
        if(spy_is_live())
        {
            //
            // Any key ends live streaming.
            //
            spy_stop();
            cli_prompt();
            continue;
        }

        if((iChar == '\r') || (iChar == '\n'))
        {
            out_nl();
            g_pcLine[g_ulLen] = 0;
            cli_execute();
            g_ulLen = 0;
            if(!spy_is_live())
            {
                cli_prompt();
            }
        }
        else if((iChar == '\b') || (iChar == 0x7F))
        {
            if(g_ulLen)
            {
                g_ulLen--;
                out_str("\b \b");
            }
        }
        else if((iChar == 0x03) || (iChar == 0x15))
        {
            //
            // Ctrl-C / Ctrl-U: discard the line.
            //
            g_ulLen = 0;
            out_nl();
            cli_prompt();
        }
        else if((iChar >= ' ') && (g_ulLen < (LINE_SIZE - 1)))
        {
            g_pcLine[g_ulLen++] = iChar;
            out_char(iChar);
        }
        out_flush();
    }
}
