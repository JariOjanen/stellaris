//*****************************************************************************
//
// cli.h - Line based command interpreter on the console.
//
//*****************************************************************************

#ifndef __CLI_H__
#define __CLI_H__

void cli_poll(void);
void cli_prompt(void);

//
// Greeting: name, I2C address and the reset-cause line (see cli.c).
//
void cli_banner(void);

#endif // __CLI_H__
