//*****************************************************************************
//
// out.h - Small, printf-free text output helpers on top of the console.
//
// Output is staged in a local buffer and pushed to the console in chunks;
// call out_flush() before waiting for input.
//
//*****************************************************************************

#ifndef __OUT_H__
#define __OUT_H__

#include <stdint.h>

void out_char(char cChar);
void out_str(const char *pcStr);
void out_hex8(uint8_t ucValue);         // "0x5A"
void out_dec(uint32_t ulValue);
void out_nl(void);
void out_flush(void);

#endif // __OUT_H__
