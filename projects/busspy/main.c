//*****************************************************************************
//
// main.c - busspy: I2C / SPI bus sniffer for the Stellaris LaunchPad.
//
// Module overview:
//   board.c        clock, SysTick, LEDs, pin map (board.h)
//   console_*.c    byte stream to the host (USB CDC or UART0)
//   out.c          printf-free text output
//   cli.c          command line
//   spy.c          application state: live / capture / dump
//   format.c       events -> Bus Pirate style text
//   sniff_i2c.c    I2C sniffer (GPIO edge interrupts)
//   sniff_spi.c    SPI sniffer (2 x SSI slave + uDMA)
//
//*****************************************************************************

#include "board.h"
#include "cli.h"
#include "console.h"
#include "out.h"
#include "spy.h"

#ifdef DEBUG
void
__error__(char *pcFilename, unsigned long ulLine)
{
    while(1)
    {
    }
}
#endif

int
main(void)
{
    int bReady = 0;

    board_init();
    con_init();
    spy_init();

    while(1)
    {
        //
        // Greet the host whenever it (re)opens the port.
        //
        if(con_ready() && !bReady)
        {
            out_nl();
            out_str("busspy - I2C/SPI sniffer, type help");
            out_nl();
            spy_info();
            cli_prompt();
        }
        bReady = con_ready();

        cli_poll();
        spy_poll();
    }
}
