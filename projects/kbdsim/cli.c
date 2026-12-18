//*****************************************************************************
//
// cli.c - Line based command interpreter on the console.
//
// Works with any terminal (screen, minicom, picocom).  The prompt is "> ";
// replies end with a new prompt.  Timed key actions (tap, type) are queued
// and run from cli_poll(), so the console stays responsive.
//
//*****************************************************************************

#include <string.h>

#include "inc/hw_types.h"
#include "driverlib/sysctl.h"
#include "board.h"
#include "cli.h"
#include "console.h"
#include "out.h"
#include "slave.h"
#include "tca8418.h"

#define LINE_SIZE       64
#define MAX_ARGS        4
#define QUEUE_SIZE      128     // power of two
#define DEFAULT_HOLD_MS 100

static char g_pcLine[LINE_SIZE];
static uint32_t g_ulLen;
static int g_bTrace;

typedef struct
{
    const char *pcName;
    void (*pfnCmd)(int argc, char **argv);
    const char *pcHelp;
}
cli_cmd_t;

//
// Keypad layout used by `type`; same as the keymap in
// fw/components/dal_keypad/src/dal_keypad.cpp (R0..R4 x C0..C2).
//
#define KEYMAP_ROWS     5
#define KEYMAP_COLS     3

static const char g_ppcKeymap[KEYMAP_ROWS][KEYMAP_COLS] =
{
    { '1', '2', '3' },
    { '4', '5', '6' },
    { '7', '8', '9' },
    { 'X', '0', 'V' },
    { 'S', 0,   0   },
};

//
// Queued key actions.
//
typedef struct
{
    uint32_t ulAt;
    uint8_t ucRow;
    uint8_t ucCol;
    uint8_t bPress;
}
key_action_t;

static key_action_t g_psQueue[QUEUE_SIZE];
static uint32_t g_ulQHead, g_ulQTail;

static const char * const g_ppcRegNames[TCA_NUM_REGS] =
{
    "-", "CFG", "INT_STAT", "KEY_LCK_EC",
    "KEY_EVENT_A", "KEY_EVENT_B", "KEY_EVENT_C", "KEY_EVENT_D",
    "KEY_EVENT_E", "KEY_EVENT_F", "KEY_EVENT_G", "KEY_EVENT_H",
    "KEY_EVENT_I", "KEY_EVENT_J", "KP_LCK_TIMER", "UNLOCK1", "UNLOCK2",
    "GPIO_INT_STAT1", "GPIO_INT_STAT2", "GPIO_INT_STAT3",
    "GPIO_DAT_STAT1", "GPIO_DAT_STAT2", "GPIO_DAT_STAT3",
    "GPIO_DAT_OUT1", "GPIO_DAT_OUT2", "GPIO_DAT_OUT3",
    "GPIO_INT_EN1", "GPIO_INT_EN2", "GPIO_INT_EN3",
    "KP_GPIO1", "KP_GPIO2", "KP_GPIO3",
    "GPI_EM1", "GPI_EM2", "GPI_EM3",
    "GPIO_DIR1", "GPIO_DIR2", "GPIO_DIR3",
    "GPIO_INT_LVL1", "GPIO_INT_LVL2", "GPIO_INT_LVL3",
    "DEBOUNCE_DIS1", "DEBOUNCE_DIS2", "DEBOUNCE_DIS3",
    "GPIO_PULL1", "GPIO_PULL2", "GPIO_PULL3",
};

static void cmd_help(int argc, char **argv);
static void print_reset_cause(void);

//
// Decimal or 0x hex.  Returns 0 on success.
//
static int
parse_num(const char *pcStr, uint32_t *pulValue)
{
    uint32_t ulBase = 10, ulDigit, ulValue = 0;

    if((pcStr[0] == '0') && ((pcStr[1] == 'x') || (pcStr[1] == 'X')))
    {
        ulBase = 16;
        pcStr += 2;
    }
    if(!*pcStr)
    {
        return(-1);
    }
    for(; *pcStr; pcStr++)
    {
        if((*pcStr >= '0') && (*pcStr <= '9'))
        {
            ulDigit = *pcStr - '0';
        }
        else if((*pcStr | 0x20) >= 'a' && (*pcStr | 0x20) <= 'f')
        {
            ulDigit = (*pcStr | 0x20) - 'a' + 10;
        }
        else
        {
            return(-1);
        }
        if(ulDigit >= ulBase)
        {
            return(-1);
        }
        ulValue = ulValue * ulBase + ulDigit;
    }
    *pulValue = ulValue;
    return(0);
}

//
// Pin name: R0..R7, C0..C9 or 0..17.
//
static int
parse_pin(const char *pcStr, uint32_t *pulPin)
{
    uint32_t ulNum;

    if(((pcStr[0] | 0x20) == 'r') && !parse_num(pcStr + 1, &ulNum) &&
       (ulNum < TCA_ROWS))
    {
        *pulPin = ulNum;
        return(0);
    }
    if(((pcStr[0] | 0x20) == 'c') && !parse_num(pcStr + 1, &ulNum) &&
       (ulNum < TCA_COLS))
    {
        *pulPin = TCA_ROWS + ulNum;
        return(0);
    }
    if(!parse_num(pcStr, &ulNum) && (ulNum < TCA_NUM_PINS))
    {
        *pulPin = ulNum;
        return(0);
    }
    return(-1);
}

static void
out_result(int iRet)
{
    switch(iRet)
    {
        case TCA_OK:
            return;
        case TCA_ERR_RANGE:
            out_str("no such key / pin");
            break;
        case TCA_ERR_NOT_KEYPAD:
            out_str("row or column not in keypad mode (KP_GPIO), ignored");
            break;
        case TCA_ERR_KEYPAD:
            out_str("pin is in keypad mode (KP_GPIO), use press/release");
            break;
        case TCA_ERR_LOCKED:
            out_str("keypad locked, event not stored");
            break;
        case TCA_ERR_OVERFLOW:
            out_str("FIFO full, OVR_FLOW_INT set");
            break;
        default:
            out_str("error");
            break;
    }
    out_nl();
}

static int
do_key(uint32_t ulRow, uint32_t ulCol, int bPress, int bEcho)
{
    int iRet = slave_key(ulRow, ulCol, bPress);

    if(bEcho)
    {
        out_str("key R");
        out_dec(ulRow);
        out_str("C");
        out_dec(ulCol);
        out_str(bPress ? " press" : " release");
        out_str(" (code ");
        out_dec(ulRow * 10 + ulCol + 1);
        out_str(")");
        out_nl();
    }
    out_result(iRet);
    return(iRet);
}

static int
queue_add(uint32_t ulAt, uint32_t ulRow, uint32_t ulCol, int bPress)
{
    key_action_t *psAction;

    if((g_ulQHead - g_ulQTail) == QUEUE_SIZE)
    {
        return(-1);
    }
    psAction = &g_psQueue[g_ulQHead & (QUEUE_SIZE - 1)];
    psAction->ulAt = ulAt;
    psAction->ucRow = ulRow;
    psAction->ucCol = ulCol;
    psAction->bPress = bPress;
    g_ulQHead++;
    return(0);
}

//
// Time the next queued action may start: after the last one in the queue.
//
static uint32_t
queue_end(void)
{
    uint32_t ulNow = board_millis();
    uint32_t ulLast;

    if(g_ulQHead == g_ulQTail)
    {
        return(ulNow);
    }
    ulLast = g_psQueue[(g_ulQHead - 1) & (QUEUE_SIZE - 1)].ulAt;
    return(((int32_t)(ulLast - ulNow) > 0) ? ulLast : ulNow);
}

//
// Press now (or after queued keys) and release ulHold ms later.  The gap
// before the next key is the same as the hold time.
//
static int
queue_tap(uint32_t ulRow, uint32_t ulCol, uint32_t ulHold)
{
    uint32_t ulAt = queue_end();

    if(g_ulQHead != g_ulQTail)
    {
        ulAt += ulHold;
    }
    if((QUEUE_SIZE - (g_ulQHead - g_ulQTail)) < 2)
    {
        out_str("key queue full");
        out_nl();
        return(-1);
    }
    queue_add(ulAt, ulRow, ulCol, 1);
    queue_add(ulAt + ulHold, ulRow, ulCol, 0);
    return(0);
}

static int
parse_key(int argc, char **argv, uint32_t *pulRow, uint32_t *pulCol)
{
    if((argc < 3) || parse_num(argv[1], pulRow) ||
       parse_num(argv[2], pulCol) || (*pulRow >= TCA_ROWS) ||
       (*pulCol >= TCA_COLS))
    {
        out_str("usage: ");
        out_str(argv[0]);
        out_str(" ROW COL  (row 0-7, col 0-9)");
        out_nl();
        return(-1);
    }
    return(0);
}

static void
cmd_press(int argc, char **argv)
{
    uint32_t ulRow, ulCol;

    if(!parse_key(argc, argv, &ulRow, &ulCol))
    {
        do_key(ulRow, ulCol, 1, 1);
    }
}

static void
cmd_release(int argc, char **argv)
{
    uint32_t ulRow, ulCol;

    if(!parse_key(argc, argv, &ulRow, &ulCol))
    {
        do_key(ulRow, ulCol, 0, 1);
    }
}

static void
cmd_tap(int argc, char **argv)
{
    uint32_t ulRow, ulCol, ulHold = DEFAULT_HOLD_MS;

    if(parse_key(argc, argv, &ulRow, &ulCol))
    {
        return;
    }
    if((argc > 3) && parse_num(argv[3], &ulHold))
    {
        out_str("usage: tap ROW COL [MS]");
        out_nl();
        return;
    }
    queue_tap(ulRow, ulCol, ulHold);
}

static void
cmd_type(int argc, char **argv)
{
    uint32_t ulHold = DEFAULT_HOLD_MS, ulRow, ulCol;
    const char *pcChar;
    char cKey;

    if((argc < 2) || ((argc > 2) && parse_num(argv[2], &ulHold)))
    {
        out_str("usage: type KEYS [MS]   e.g. type 1234V");
        out_nl();
        return;
    }

    for(pcChar = argv[1]; *pcChar; pcChar++)
    {
        cKey = *pcChar;
        if((cKey >= 'a') && (cKey <= 'z'))
        {
            cKey -= 'a' - 'A';
        }
        for(ulRow = 0; ulRow < KEYMAP_ROWS; ulRow++)
        {
            for(ulCol = 0; ulCol < KEYMAP_COLS; ulCol++)
            {
                if(g_ppcKeymap[ulRow][ulCol] == cKey)
                {
                    goto found;
                }
            }
        }
        out_str("no key '");
        out_char(*pcChar);
        out_str("' in keymap");
        out_nl();
        continue;
found:
        if(queue_tap(ulRow, ulCol, ulHold))
        {
            return;
        }
    }
}

static void
cmd_keymap(int argc, char **argv)
{
    uint32_t ulRow, ulCol;

    out_str("      C0 C1 C2");
    out_nl();
    for(ulRow = 0; ulRow < KEYMAP_ROWS; ulRow++)
    {
        out_str("  R");
        out_dec(ulRow);
        out_str("  ");
        for(ulCol = 0; ulCol < KEYMAP_COLS; ulCol++)
        {
            out_char(' ');
            out_char(g_ppcKeymap[ulRow][ulCol] ? g_ppcKeymap[ulRow][ulCol]
                                               : '-');
            out_char(' ');
        }
        out_nl();
    }
}

static void
cmd_gpi(int argc, char **argv)
{
    uint32_t ulPin, ulLevel;

    if((argc != 3) || parse_pin(argv[1], &ulPin) ||
       parse_num(argv[2], &ulLevel) || (ulLevel > 1))
    {
        out_str("usage: gpi PIN 0|1   (PIN R0-R7, C0-C9)");
        out_nl();
        return;
    }
    out_result(slave_gpi(ulPin, ulLevel));
}

static void
cmd_int(int argc, char **argv)
{
    slave_stats_t sStats;

    if((argc == 2) && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off")))
    {
        slave_int_force(!strcmp(argv[1], "on"));
    }
    else if(argc != 1)
    {
        out_str("usage: int [on|off]");
        out_nl();
        return;
    }
    slave_stats(&sStats);
    out_str("int ");
    out_str(sStats.bIntForced ? "on" : "off");
    out_str(", INT ");
    out_str(sStats.bInt ? "asserted (low)" : "released");
    out_nl();
}

static void
cmd_adm(int argc, char **argv)
{
    if((argc == 2) && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off")))
    {
        board_adm(!strcmp(argv[1], "on"));
    }
    else if(argc != 1)
    {
        out_str("usage: adm [on|off]");
        out_nl();
        return;
    }
    out_str("adm ");
    out_str(board_adm_get() ? "on (low)" : "off (released)");
    out_nl();
}

static void
cmd_rst(int argc, char **argv)
{
    uint32_t ulMs = RST_DEFAULT_MS;

    if((argc > 2) || ((argc == 2) &&
       (parse_num(argv[1], &ulMs) || (ulMs == 0) || (ulMs > 60000))))
    {
        out_str("usage: rst [MS]      MS = 1..60000, default ");
        out_dec(RST_DEFAULT_MS);
        out_nl();
        return;
    }
    board_rst(ulMs);
    out_str("DUT reset low for ");
    out_dec(ulMs);
    out_str(" ms");
    out_nl();
}

static void
cmd_regs(int argc, char **argv)
{
    uint8_t pucRegs[TCA_NUM_REGS];
    uint32_t ulReg;

    slave_regs(pucRegs);
    for(ulReg = 1; ulReg < TCA_NUM_REGS; ulReg++)
    {
        out_hex8(ulReg);
        out_char(' ');
        out_str(g_ppcRegNames[ulReg]);
        out_char(' ');
        for(uint32_t ulPad = strlen(g_ppcRegNames[ulReg]); ulPad < 15; ulPad++)
        {
            out_char(' ');
        }
        out_hex8(pucRegs[ulReg]);
        out_nl();
        out_flush();
    }
}

static void
cmd_trace(int argc, char **argv)
{
    if((argc == 2) && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off")))
    {
        g_bTrace = !strcmp(argv[1], "on");
        slave_trace_enable(g_bTrace);
    }
    out_str("trace ");
    out_str(g_bTrace ? "on" : "off");
    out_nl();
}

static void
cmd_reset(int argc, char **argv)
{
    g_ulQTail = g_ulQHead;
    slave_reset();
    out_str("registers reset to power-on state");
    out_nl();
}

static void
cmd_status(int argc, char **argv)
{
    uint8_t pucRegs[TCA_NUM_REGS];
    slave_stats_t sStats;

    slave_regs(pucRegs);
    slave_stats(&sStats);

    out_str("I2C addr ");
    out_hex8(TCA_I2C_ADDR);
    out_str(", reads ");
    out_dec(sStats.ulReads);
    out_str(", writes ");
    out_dec(sStats.ulWrites);
    out_nl();
    out_str("INT ");
    out_str(sStats.bInt ? "asserted (low)" : "released");
    if(sStats.bIntForced)
    {
        out_str(" (forced)");
    }
    out_str(", ADM ");
    out_str(board_adm_get() ? "on (low)" : "off");
    out_str(", RST ");
    out_str(board_rst_active() ? "low" : "high");
    out_str(", CFG ");
    out_hex8(pucRegs[TCA_CFG]);
    out_str(", INT_STAT ");
    out_hex8(pucRegs[TCA_INT_STAT]);
    out_str(", FIFO ");
    out_dec(pucRegs[TCA_KEY_LCK_EC] & TCA_EC_KEC_M);
    out_nl();
    print_reset_cause();
    out_str("keypad rows ");
    out_hex8(pucRegs[TCA_KP_GPIO1]);
    out_str(", cols ");
    out_hex8(pucRegs[TCA_KP_GPIO1 + 1]);
    out_char(' ');
    out_hex8(pucRegs[TCA_KP_GPIO1 + 2]);
    out_str(", queued key actions ");
    out_dec(g_ulQHead - g_ulQTail);
    out_nl();
    if(sStats.ulTraceLost)
    {
        out_str("trace entries lost ");
        out_dec(sStats.ulTraceLost);
        out_nl();
    }
}

static const cli_cmd_t g_psCmds[] =
{
    { "help",    cmd_help,    "this text" },
    { "press",   cmd_press,   "press ROW COL       key down" },
    { "release", cmd_release, "release ROW COL     key up" },
    { "tap",     cmd_tap,     "tap ROW COL [MS]    press, release after MS (100)" },
    { "type",    cmd_type,    "type KEYS [MS]      tap keys by keymap label" },
    { "keymap",  cmd_keymap,  "show the keymap used by type" },
    { "gpi",     cmd_gpi,     "gpi PIN 0|1         drive a GPI pin (R0-R7, C0-C9)" },
    { "int",     cmd_int,     "int [on|off]        hold INT low / follow the model" },
    { "adm",     cmd_adm,     "adm [on|off]        press / release the admin button" },
    { "rst",     cmd_rst,     "rst [MS]            pulse DUT reset low (default 100 ms)" },
    { "regs",    cmd_regs,    "dump the registers" },
    { "trace",   cmd_trace,   "trace on|off        log I2C register accesses" },
    { "reset",   cmd_reset,   "power-on reset of the registers" },
    { "status",  cmd_status,  "INT, FIFO, bus counters, reset cause" },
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
    out_str("Key event code = ROW * 10 + COL + 1, bit 7 = pressed.");
    out_nl();
}

//
// "reset cause: brown-out (RESC 0x04), up 12 s": why the LaunchPad last
// restarted and how long ago.  The bench parses this line (greeting and
// status); a small uptime means kbdsim has just restarted, and its I2C slave
// did not answer while it did.
//
static const struct
{
    uint32_t ulBit;
    const char *pcName;
}
g_psCauses[] =
{
    { SYSCTL_CAUSE_POR,     "power-on" },
    { SYSCTL_CAUSE_BOR,     "brown-out" },
    { SYSCTL_CAUSE_EXT,     "pin" },
    { SYSCTL_CAUSE_SW,      "software" },
    { SYSCTL_CAUSE_WDOG0,   "watchdog0" },
    { SYSCTL_CAUSE_WDOG1,   "watchdog1" },
    { BOARD_CAUSE_MOSCFAIL, "osc-fail" },
};

static void
print_reset_cause(void)
{
    uint32_t ulCause = board_reset_cause();
    uint32_t ulIdx;
    int bFirst = 1;

    out_str("reset cause: ");
    for(ulIdx = 0; ulIdx < sizeof(g_psCauses) / sizeof(g_psCauses[0]); ulIdx++)
    {
        if(ulCause & g_psCauses[ulIdx].ulBit)
        {
            if(!bFirst)
            {
                out_char('+');
            }
            out_str(g_psCauses[ulIdx].pcName);
            bFirst = 0;
        }
    }
    if(bFirst)
    {
        out_str("unknown");
    }
    out_str(" (RESC ");
    out_hex8((uint8_t)ulCause);
    if(ulCause & BOARD_CAUSE_MOSCFAIL)
    {
        out_str(" +MOSCFAIL");
    }
    out_str("), up ");
    out_dec(board_millis() / 1000);
    out_str(" s");
    out_nl();
}

void
cli_banner(void)
{
    out_nl();
    out_str("kbdsim - TCA8418 simulator on I2C ");
    out_hex8(TCA_I2C_ADDR);
    out_str(", type help");
    out_nl();
    print_reset_cause();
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

//
// Run due key actions and print the bus trace.
//
static void
cli_background(void)
{
    key_action_t *psAction;
    trace_t sEntry;
    int bOutput = 0;

    while(g_ulQTail != g_ulQHead)
    {
        psAction = &g_psQueue[g_ulQTail & (QUEUE_SIZE - 1)];
        if((int32_t)(board_millis() - psAction->ulAt) < 0)
        {
            break;
        }
        if(do_key(psAction->ucRow, psAction->ucCol, psAction->bPress,
                  g_bTrace) || g_bTrace)
        {
            bOutput = 1;
        }
        g_ulQTail++;
    }

    while(slave_trace(&sEntry))
    {
        out_str("i2c ");
        out_char(sEntry.ucOp);
        out_char(' ');
        out_hex8(sEntry.ucReg);
        out_str((sEntry.ucOp == TRACE_READ) ? " -> " : " <- ");
        out_hex8(sEntry.ucValue);
        if(sEntry.ucReg < TCA_NUM_REGS)
        {
            out_str("  ");
            out_str(g_ppcRegNames[sEntry.ucReg]);
        }
        out_nl();
        bOutput = 1;
    }

    if(bOutput)
    {
        out_flush();
    }
}

void
cli_poll(void)
{
    int iChar;

    cli_background();

    while((iChar = con_getc()) >= 0)
    {
        if((iChar == '\r') || (iChar == '\n'))
        {
            out_nl();
            g_pcLine[g_ulLen] = 0;
            cli_execute();
            g_ulLen = 0;
            cli_prompt();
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
            // Ctrl-C / Ctrl-U: discard the line, Ctrl-C also drops queued
            // key actions.
            //
            if(iChar == 0x03)
            {
                g_ulQTail = g_ulQHead;
            }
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
