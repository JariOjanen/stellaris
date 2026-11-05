//*****************************************************************************
//
// format.h - Turn sniffer events into Bus Pirate style text.
//
//   I2C:  [0xA0+ 0x10+[0xA1+ 0x55 0x66-]
//         [ = START / repeated START, ] = STOP, + = ACK, - = NACK
//   SPI:  [0x9F(0xFF) 0x00(0xEF) 0x00(0x40)]
//         [ ] = CS asserted / released, MOSI(MISO)
//
// Each STOP ends the line; without STOPs a line is broken every
// FMT_PER_LINE bytes.
//
//*****************************************************************************

#ifndef __FORMAT_H__
#define __FORMAT_H__

#include "sniffer.h"

#define FMT_PER_LINE    16

void fmt_reset(void);
void fmt_event(const spy_event_t *psEvent);
void fmt_end(void);

#endif // __FORMAT_H__
