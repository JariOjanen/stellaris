//*****************************************************************************
//
// slave.h - TCA8418 on the I2C1 slave and the INT pin.
//
// The I2C interrupt owns the register model; the functions below take the
// model from the main loop with that interrupt masked.
//
//*****************************************************************************

#ifndef __SLAVE_H__
#define __SLAVE_H__

#include <stdint.h>

//
// One logged register access.
//
#define TRACE_READ          'R'
#define TRACE_WRITE         'W'

typedef struct
{
    uint8_t ucOp;
    uint8_t ucReg;
    uint8_t ucValue;
}
trace_t;

void slave_init(void);
void slave_poll(void);

//
// Model access from the main loop, return TCA_OK or a TCA_ERR_* code.
//
int slave_key(uint32_t ulRow, uint32_t ulCol, int bPressed);
int slave_gpi(uint32_t ulPin, int bLevel);
void slave_reset(void);

//
// Hold INT asserted regardless of the model (bOn), or let it follow the
// model again.  The register model itself is not touched.
//
void slave_int_force(int bOn);

//
// Snapshot of all registers (TCA_NUM_REGS bytes) without side effects.
//
void slave_regs(uint8_t *pucRegs);

//
// Register access log.  slave_trace() returns 0 when the log is empty.
//
void slave_trace_enable(int bOn);
int slave_trace(trace_t *psEntry);

typedef struct
{
    uint32_t ulReads;
    uint32_t ulWrites;
    uint32_t ulTraceLost;
    int bInt;
    int bIntForced;
}
slave_stats_t;

void slave_stats(slave_stats_t *psStats);

#endif // __SLAVE_H__
