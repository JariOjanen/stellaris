//*****************************************************************************
//
// slave.c - TCA8418 on the I2C1 slave and the INT pin.
//
// The LM4F I2C slave stretches SCL until a received byte is read or a byte
// to send is written, so every bus byte is handled in the interrupt with no
// timing pressure:
//   RREQ + FBR  first byte after address+W: register address
//   RREQ        following bytes: register writes
//   TREQ        master reads: next register value
//
// The INT pin and the blue LED follow tca_int() after every access.
//
//*****************************************************************************

#include "inc/hw_i2c.h"
#include "inc/hw_ints.h"
#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"
#include "driverlib/i2c.h"
#include "driverlib/interrupt.h"
#include "driverlib/pin_map.h"
#include "driverlib/rom.h"
#include "driverlib/sysctl.h"
#include "board.h"
#include "slave.h"
#include "tca8418.h"

#define TRACE_SIZE          256     // power of two
#define ACTIVITY_MS         50

static trace_t g_psTrace[TRACE_SIZE];
static volatile uint32_t g_ulTraceHead, g_ulTraceTail;
static volatile int g_bTrace;
static volatile uint32_t g_ulTraceLost;
static volatile uint32_t g_ulReads, g_ulWrites;
static volatile uint32_t g_ulActivity;      // millis of the last access
static volatile int g_bIntForce;            // INT held low by the console

static void
trace_add(uint8_t ucOp, uint8_t ucReg, uint8_t ucValue)
{
    trace_t *psEntry;

    if(!g_bTrace)
    {
        return;
    }
    if((g_ulTraceHead - g_ulTraceTail) == TRACE_SIZE)
    {
        g_ulTraceLost++;
        return;
    }
    psEntry = &g_psTrace[g_ulTraceHead & (TRACE_SIZE - 1)];
    psEntry->ucOp = ucOp;
    psEntry->ucReg = ucReg;
    psEntry->ucValue = ucValue;
    g_ulTraceHead++;
}

//
// INT is open drain, active low.  It is asserted while the model asks for
// it or the console forces it.  Called with the model owned.
//
static void
int_update(void)
{
    int bInt = g_bIntForce || tca_int();

    ROM_GPIOPinWrite(TCA_INT_PORT, TCA_INT_PIN, bInt ? 0 : TCA_INT_PIN);
    board_led(LED_BLUE, bInt);
}

void
I2C1IntHandler(void)
{
    unsigned long ulStatus;
    uint8_t ucReg, ucValue;

    I2CSlaveIntClearEx(TCA_I2C_BASE, I2CSlaveIntStatusEx(TCA_I2C_BASE, true));
    ulStatus = I2CSlaveStatus(TCA_I2C_BASE);

    if(ulStatus & I2C_SCSR_TREQ)
    {
        ucReg = tca_bus_addr();
        ucValue = tca_bus_read();
        I2CSlaveDataPut(TCA_I2C_BASE, ucValue);
        g_ulReads++;
        trace_add(TRACE_READ, ucReg, ucValue);
    }
    else if(ulStatus & I2C_SCSR_RREQ)
    {
        ucValue = I2CSlaveDataGet(TCA_I2C_BASE);
        if(ulStatus & I2C_SCSR_FBR)
        {
            tca_bus_write(ucValue, 1);
        }
        else
        {
            ucReg = tca_bus_addr();
            tca_bus_write(ucValue, 0);
            g_ulWrites++;
            trace_add(TRACE_WRITE, ucReg, ucValue);
        }
    }
    else
    {
        return;
    }

    int_update();
    board_led(LED_GREEN, 1);
    g_ulActivity = board_millis();
}

static void
model_lock(void)
{
    ROM_IntDisable(TCA_I2C_INT);
}

static void
model_unlock(void)
{
    int_update();
    ROM_IntEnable(TCA_I2C_INT);
}

void
slave_init(void)
{
    tca_reset();

    //
    // INT: open drain with weak pull-up, released.
    //
    ROM_SysCtlPeripheralEnable(TCA_I2C_GPIO_PERIPH);
    ROM_GPIOPinWrite(TCA_INT_PORT, TCA_INT_PIN, TCA_INT_PIN);
    ROM_GPIOPinTypeGPIOOutputOD(TCA_INT_PORT, TCA_INT_PIN);
    ROM_GPIOPadConfigSet(TCA_INT_PORT, TCA_INT_PIN, GPIO_STRENGTH_2MA,
                         GPIO_PIN_TYPE_OD_WPU);

    //
    // I2C pins.  The internal pull-ups (~20k) are only a fallback; the bus
    // should have real ones.
    //
    ROM_SysCtlPeripheralEnable(TCA_I2C_PERIPH);
    ROM_GPIOPinConfigure(TCA_I2C_SCL_CFG);
    ROM_GPIOPinConfigure(TCA_I2C_SDA_CFG);
    GPIOPinTypeI2CSCL(TCA_I2C_PORT, TCA_I2C_SCL);
    ROM_GPIOPinTypeI2C(TCA_I2C_PORT, TCA_I2C_SDA);
    ROM_GPIOPadConfigSet(TCA_I2C_PORT, TCA_I2C_SCL, GPIO_STRENGTH_2MA,
                         GPIO_PIN_TYPE_STD_WPU);
    ROM_GPIOPadConfigSet(TCA_I2C_PORT, TCA_I2C_SDA, GPIO_STRENGTH_2MA,
                         GPIO_PIN_TYPE_OD_WPU);

    I2CSlaveInit(TCA_I2C_BASE, TCA_I2C_ADDR);
    I2CSlaveIntEnableEx(TCA_I2C_BASE, I2C_SLAVE_INT_DATA);
    ROM_IntPrioritySet(TCA_I2C_INT, PRIO_I2C_SLAVE);
    ROM_IntEnable(TCA_I2C_INT);
}

void
slave_poll(void)
{
    if((board_millis() - g_ulActivity) > ACTIVITY_MS)
    {
        board_led(LED_GREEN, 0);
    }
}

int
slave_key(uint32_t ulRow, uint32_t ulCol, int bPressed)
{
    int iRet;

    model_lock();
    iRet = tca_key(ulRow, ulCol, bPressed);
    model_unlock();
    if(iRet == TCA_ERR_OVERFLOW)
    {
        board_led(LED_RED, 1);
    }
    return(iRet);
}

int
slave_gpi(uint32_t ulPin, int bLevel)
{
    int iRet;

    model_lock();
    iRet = tca_gpi(ulPin, bLevel);
    model_unlock();
    if(iRet == TCA_ERR_OVERFLOW)
    {
        board_led(LED_RED, 1);
    }
    return(iRet);
}

void
slave_reset(void)
{
    model_lock();
    tca_reset();
    model_unlock();
    board_led(LED_RED, 0);
}

void
slave_int_force(int bOn)
{
    model_lock();
    g_bIntForce = bOn;
    model_unlock();
}

void
slave_regs(uint8_t *pucRegs)
{
    uint8_t ucReg;

    model_lock();
    for(ucReg = 0; ucReg < TCA_NUM_REGS; ucReg++)
    {
        pucRegs[ucReg] = tca_peek(ucReg);
    }
    model_unlock();
}

void
slave_trace_enable(int bOn)
{
    model_lock();
    g_bTrace = bOn;
    g_ulTraceTail = g_ulTraceHead;
    model_unlock();
}

int
slave_trace(trace_t *psEntry)
{
    if(g_ulTraceTail == g_ulTraceHead)
    {
        return(0);
    }
    *psEntry = g_psTrace[g_ulTraceTail & (TRACE_SIZE - 1)];
    g_ulTraceTail++;
    return(1);
}

void
slave_stats(slave_stats_t *psStats)
{
    model_lock();
    psStats->ulReads = g_ulReads;
    psStats->ulWrites = g_ulWrites;
    psStats->ulTraceLost = g_ulTraceLost;
    psStats->bInt = g_bIntForce || tca_int();
    psStats->bIntForced = g_bIntForce;
    model_unlock();
}
