//*****************************************************************************
//
// tca8418.c - Register model of the TI TCA8418 keypad scan controller.
//
// Behavior follows the datasheet (SCPS215):
//   - Key events go to a 10 entry FIFO as row * 10 + col + 1, bit 7 set on
//     press.  Only keys whose row and column are set in KP_GPIO1..3 exist.
//   - Reading KEY_EVENT_A pops the FIFO (0 when empty); KEY_EVENT_B..J show
//     the following entries.  KEY_LCK_EC[3:0] is the event count.
//   - FIFO full: OVR_FLOW_INT is set, and the new event is dropped
//     (CFG.OVR_FLOW_M = 0) or pushes out the oldest one (OVR_FLOW_M = 1).
//   - INT_STAT bits are cleared by writing 1, GPIO_INT_STAT1..3 by reading.
//   - GPI pins (not in keypad mode, GPIO_DIR = 0): with GPI_EM set both edges
//     go to the FIFO as 97 + pin (bit 7 = active level per GPIO_INT_LVL) and
//     raise K_INT; otherwise an edge to the GPIO_INT_LVL level sets
//     GPIO_INT_STAT and GPI_INT when GPIO_INT_EN is set.
//   - Keypad lock (KEY_LCK_EC.K_LCK_EN): key events are discarded until the
//     UNLOCK1 key and then the UNLOCK2 key are pressed, which clears
//     K_LCK_EN and sets K_LCK_INT.
//   - INT is asserted while an INT_STAT bit is set whose CFG enable is set.
//
//*****************************************************************************

#include <string.h>

#include "tca8418.h"

static uint8_t g_pucReg[TCA_NUM_REGS];
static uint8_t g_pucFifo[TCA_FIFO_SIZE];
static uint32_t g_ulFifoCount;
static uint16_t g_pusKeyDown[TCA_ROWS];     // bit per column
static uint32_t g_ulPinLevel;               // bit per pin, 1 = high
static uint8_t g_ucAddr;                    // I2C register pointer
static int g_bUnlockArmed;                  // UNLOCK1 key seen while locked

//
// Bit ulPin of a 3 register bank starting at ucBase.
//
static int
bank_bit(uint8_t ucBase, uint32_t ulPin)
{
    return((g_pucReg[ucBase + (ulPin / 8)] >> (ulPin % 8)) & 1);
}

static void
bank_set(uint8_t ucBase, uint32_t ulPin)
{
    g_pucReg[ucBase + (ulPin / 8)] |= 1 << (ulPin % 8);
}

//
// Registers that are part of a 3 register pin bank, and so have only bits
// 0..1 (C8, C9) in their third register.
//
static int
is_bank3(uint8_t ucReg)
{
    return((ucReg >= TCA_GPIO_INT_STAT1) && (ucReg < TCA_NUM_REGS) &&
           (((ucReg - TCA_GPIO_INT_STAT1) % 3) == 2));
}

static void
fifo_push(uint8_t ucEvent)
{
    if(g_ulFifoCount == TCA_FIFO_SIZE)
    {
        g_pucReg[TCA_INT_STAT] |= TCA_INT_OVR_FLOW;
        if(!(g_pucReg[TCA_CFG] & TCA_CFG_OVR_FLOW_M))
        {
            return;
        }
        memmove(g_pucFifo, g_pucFifo + 1, TCA_FIFO_SIZE - 1);
        g_ulFifoCount--;
    }
    g_pucFifo[g_ulFifoCount++] = ucEvent;
    g_pucReg[TCA_INT_STAT] |= TCA_INT_K;
}

static uint8_t
fifo_pop(void)
{
    uint8_t ucEvent;

    if(!g_ulFifoCount)
    {
        return(0);
    }
    ucEvent = g_pucFifo[0];
    g_ulFifoCount--;
    memmove(g_pucFifo, g_pucFifo + 1, g_ulFifoCount);
    return(ucEvent);
}

void
tca_reset(void)
{
    memset(g_pucReg, 0, sizeof(g_pucReg));
    memset(g_pusKeyDown, 0, sizeof(g_pusKeyDown));
    g_ulFifoCount = 0;
    g_ulPinLevel = (1 << TCA_NUM_PINS) - 1;
    g_ucAddr = 0;
    g_bUnlockArmed = 0;
}

uint8_t
tca_peek(uint8_t ucReg)
{
    uint32_t ulPin, ulBit;
    uint8_t ucValue;

    if(ucReg >= TCA_NUM_REGS)
    {
        return(0);
    }
    if(ucReg == TCA_KEY_LCK_EC)
    {
        return((g_pucReg[ucReg] & ~TCA_EC_KEC_M) | g_ulFifoCount);
    }
    if((ucReg >= TCA_KEY_EVENT_A) && (ucReg <= TCA_KEY_EVENT_J))
    {
        ulPin = ucReg - TCA_KEY_EVENT_A;
        return((ulPin < g_ulFifoCount) ? g_pucFifo[ulPin] : 0);
    }
    if((ucReg >= TCA_GPIO_DAT_STAT1) && (ucReg < TCA_GPIO_DAT_STAT1 + 3))
    {
        //
        // Outputs read back GPIO_DAT_OUT, everything else the pin level.
        //
        ucValue = 0;
        for(ulBit = 0; ulBit < 8; ulBit++)
        {
            ulPin = (ucReg - TCA_GPIO_DAT_STAT1) * 8 + ulBit;
            if(ulPin >= TCA_NUM_PINS)
            {
                break;
            }
            if(bank_bit(TCA_GPIO_DIR1, ulPin) && !bank_bit(TCA_KP_GPIO1, ulPin))
            {
                ucValue |= bank_bit(TCA_GPIO_DAT_OUT1, ulPin) << ulBit;
            }
            else
            {
                ucValue |= ((g_ulPinLevel >> ulPin) & 1) << ulBit;
            }
        }
        return(ucValue);
    }
    return(g_pucReg[ucReg]);
}

uint8_t
tca_read(uint8_t ucReg)
{
    uint8_t ucValue = tca_peek(ucReg);

    if(ucReg == TCA_KEY_EVENT_A)
    {
        fifo_pop();
    }
    else if((ucReg >= TCA_GPIO_INT_STAT1) && (ucReg < TCA_GPIO_INT_STAT1 + 3))
    {
        g_pucReg[ucReg] = 0;
    }
    return(ucValue);
}

void
tca_write(uint8_t ucReg, uint8_t ucValue)
{
    if((ucReg >= TCA_NUM_REGS) || (ucReg == 0))
    {
        return;
    }
    if(is_bank3(ucReg))
    {
        ucValue &= 0x03;
    }

    switch(ucReg)
    {
        case TCA_INT_STAT:
        {
            g_pucReg[ucReg] &= ~(ucValue & 0x1F);
            break;
        }

        case TCA_KEY_LCK_EC:
        {
            //
            // Only K_LCK_EN is writable; the rest is status.
            //
            g_pucReg[ucReg] = (g_pucReg[ucReg] & ~TCA_EC_K_LCK_EN) |
                              (ucValue & TCA_EC_K_LCK_EN);
            g_bUnlockArmed = 0;
            break;
        }

        default:
        {
            if(((ucReg >= TCA_KEY_EVENT_A) && (ucReg <= TCA_KEY_EVENT_J)) ||
               ((ucReg >= TCA_GPIO_INT_STAT1) &&
                (ucReg < TCA_GPIO_DAT_STAT1 + 3)))
            {
                //
                // Read only.
                //
                break;
            }
            g_pucReg[ucReg] = ucValue;
            break;
        }
    }
}

void
tca_bus_write(uint8_t ucByte, int bFirst)
{
    if(bFirst)
    {
        g_ucAddr = ucByte;
        return;
    }
    tca_write(g_ucAddr, ucByte);
    if(g_pucReg[TCA_CFG] & TCA_CFG_AI)
    {
        g_ucAddr = (g_ucAddr + 1) % TCA_NUM_REGS;
    }
}

uint8_t
tca_bus_read(void)
{
    uint8_t ucValue = tca_read(g_ucAddr);

    if(g_pucReg[TCA_CFG] & TCA_CFG_AI)
    {
        g_ucAddr = (g_ucAddr + 1) % TCA_NUM_REGS;
    }
    return(ucValue);
}

uint8_t
tca_bus_addr(void)
{
    return(g_ucAddr);
}

int
tca_key(uint32_t ulRow, uint32_t ulCol, int bPressed)
{
    uint16_t usBit;
    uint8_t ucCode;
    int bFull;

    if((ulRow >= TCA_ROWS) || (ulCol >= TCA_COLS))
    {
        return(TCA_ERR_RANGE);
    }
    if(!bank_bit(TCA_KP_GPIO1, ulRow) || !bank_bit(TCA_KP_GPIO1, 8 + ulCol))
    {
        return(TCA_ERR_NOT_KEYPAD);
    }

    //
    // A key that is already down (or up) does not make a new event.
    //
    usBit = 1 << ulCol;
    if(!(g_pusKeyDown[ulRow] & usBit) == !bPressed)
    {
        return(TCA_OK);
    }
    g_pusKeyDown[ulRow] ^= usBit;

    ucCode = ulRow * 10 + ulCol + 1;
    if(g_pucReg[TCA_KEY_LCK_EC] & TCA_EC_K_LCK_EN)
    {
        if(bPressed)
        {
            if(g_bUnlockArmed && (ucCode == g_pucReg[TCA_UNLOCK2]))
            {
                g_pucReg[TCA_KEY_LCK_EC] &= ~TCA_EC_K_LCK_EN;
                g_pucReg[TCA_INT_STAT] |= TCA_INT_K_LCK;
                g_bUnlockArmed = 0;
            }
            else
            {
                g_bUnlockArmed = (ucCode == g_pucReg[TCA_UNLOCK1]);
            }
        }
        return(TCA_ERR_LOCKED);
    }

    bFull = (g_ulFifoCount == TCA_FIFO_SIZE);
    fifo_push(ucCode | (bPressed ? TCA_EV_PRESS : 0));
    return(bFull ? TCA_ERR_OVERFLOW : TCA_OK);
}

int
tca_gpi(uint32_t ulPin, int bLevel)
{
    int bActive, bFull;

    if(ulPin >= TCA_NUM_PINS)
    {
        return(TCA_ERR_RANGE);
    }
    if(bank_bit(TCA_KP_GPIO1, ulPin))
    {
        return(TCA_ERR_KEYPAD);
    }
    bLevel = bLevel ? 1 : 0;
    if((int)((g_ulPinLevel >> ulPin) & 1) == bLevel)
    {
        return(TCA_OK);
    }
    g_ulPinLevel ^= 1 << ulPin;

    if(bank_bit(TCA_GPIO_DIR1, ulPin))
    {
        //
        // Output: the level change is not seen as an input event.
        //
        return(TCA_OK);
    }

    bActive = (bLevel == bank_bit(TCA_GPIO_INT_LVL1, ulPin));
    if(bank_bit(TCA_GPI_EM1, ulPin))
    {
        bFull = (g_ulFifoCount == TCA_FIFO_SIZE);
        fifo_push((TCA_GPI_CODE_BASE + ulPin) | (bActive ? TCA_EV_PRESS : 0));
        if(bFull)
        {
            return(TCA_ERR_OVERFLOW);
        }
    }
    else if(bActive && bank_bit(TCA_GPIO_INT_EN1, ulPin))
    {
        bank_set(TCA_GPIO_INT_STAT1, ulPin);
        g_pucReg[TCA_INT_STAT] |= TCA_INT_GPI;
    }
    return(TCA_OK);
}

int
tca_int(void)
{
    uint8_t ucCfg = g_pucReg[TCA_CFG];
    uint8_t ucMask = 0;

    if(ucCfg & TCA_CFG_KE_IEN)
    {
        ucMask |= TCA_INT_K;
    }
    if(ucCfg & TCA_CFG_GPI_IEN)
    {
        ucMask |= TCA_INT_GPI;
    }
    if(ucCfg & TCA_CFG_K_LCK_IEN)
    {
        ucMask |= TCA_INT_K_LCK;
    }
    if(ucCfg & TCA_CFG_OVR_FLOW_IEN)
    {
        ucMask |= TCA_INT_OVR_FLOW;
    }
    return((g_pucReg[TCA_INT_STAT] & ucMask) != 0);
}
