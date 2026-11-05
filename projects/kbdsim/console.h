//*****************************************************************************
//
// console.h - Byte stream to the host.
//
// One backend is linked in, selected in the Makefile:
//   console_usb.c   USB CDC ACM on the LaunchPad DEVICE port (default, fast)
//   console_uart.c  UART0 through the ICDI debug port virtual COM port
//
//*****************************************************************************

#ifndef __CONSOLE_H__
#define __CONSOLE_H__

#include <stdint.h>

//
// Initialize the backend.  Interrupts must be enabled by the caller.
//
void con_init(void);

//
// Returns non-zero when a host has the port open and output can flow.
// When no host is listening, output is discarded instead of blocking.
//
int con_ready(void);

//
// Returns the next received character or -1 if none is available.
//
int con_getc(void);

//
// Write ulLen bytes, waiting for buffer space as needed.  Returns without
// writing everything only if the host goes away.
//
void con_write(const char *pcData, uint32_t ulLen);

#endif // __CONSOLE_H__
