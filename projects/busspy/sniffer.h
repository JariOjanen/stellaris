//*****************************************************************************
//
// sniffer.h - Common interface implemented by every bus sniffer.
//
// A sniffer captures bus traffic in interrupt/DMA context into the shared
// capture memory (g_pucCapMem) and hands it back to the main loop as a
// stream of bus-independent events.  The formatter (format.c) turns events
// into text, so adding a new bus means writing one more sniffer_t.
//
// Two capture styles share the same code path:
//   live     the main loop drains events while capturing; the buffer is a
//            ring and an EV_OVERFLOW event is produced if it ever laps.
//   capture  nothing is read while capturing; the sniffer stops by itself
//            when the buffer is full.  dump() then rewinds and reads it all,
//            as many times as wanted.
//
//*****************************************************************************

#ifndef __SNIFFER_H__
#define __SNIFFER_H__

#include <stdint.h>

//
// Event types.
//
#define EV_START        1       // I2C (repeated) START, SPI CS asserted
#define EV_STOP         2       // I2C STOP, SPI CS released
#define EV_DATA         3       // one byte (see flags)
#define EV_OVERFLOW     4       // data was lost here

//
// EV_DATA flags.
//
#define EVF_NACK        0x01    // I2C: byte was not acknowledged
#define EVF_DUPLEX      0x02    // SPI: ucData = MOSI, ucData2 = MISO

typedef struct
{
    uint8_t ucType;
    uint8_t ucFlags;
    uint8_t ucData;
    uint8_t ucData2;
}
spy_event_t;

typedef struct
{
    //
    // Short name used on the command line ("i2c", "spi").
    //
    const char *pcName;

    //
    // Claim / release pins and peripherals when the bus is (de)selected.
    //
    void (*pfnSelect)(void);
    void (*pfnDeselect)(void);

    //
    // Start capturing (bLive = ring mode) and stop.
    //
    void (*pfnStart)(int bLive);
    void (*pfnStop)(void);

    //
    // Non-zero while capturing.  A capture-mode sniffer clears it by itself
    // when the buffer is full.
    //
    int (*pfnRunning)(void);

    //
    // Reset the read position to the oldest captured data.
    //
    void (*pfnRewind)(void);

    //
    // Fetch the next event.  Returns 0 when nothing (more) is available.
    //
    int (*pfnRead)(spy_event_t *psEvent);

    //
    // Number of captured units (bytes or events) and buffer capacity.
    //
    uint32_t (*pfnCount)(void);
    uint32_t (*pfnCapacity)(void);

    //
    // Handle "set <key> <value>" for bus specific settings.  Returns 0 on
    // success.  May be NULL.
    //
    int (*pfnSet)(const char *pcKey, const char *pcValue);

    //
    // Print settings and wiring.  May be NULL.
    //
    void (*pfnInfo)(void);
}
sniffer_t;

extern const sniffer_t g_sI2CSniffer;
extern const sniffer_t g_sSPISniffer;

//
// Shared capture memory; only one sniffer is active at a time.
//
#define CAPMEM_SIZE     (18 * 1024)
extern uint8_t g_pucCapMem[CAPMEM_SIZE];

#endif // __SNIFFER_H__
