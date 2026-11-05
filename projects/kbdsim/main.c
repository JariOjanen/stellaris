//*****************************************************************************
//
// main.c - kbdsim: TCA8418 keypad controller simulator on the LaunchPad.
//
// The LaunchPad answers on I2C as a TCA8418 (address 0x34) and drives its
// INT pin; key presses are injected from the console.
//
// Module overview:
//   board.c        clock, SysTick, LEDs, pin map (board.h)
//   console_*.c    byte stream to the host (USB CDC or UART0)
//   out.c          printf-free text output
//   cli.c          command line, timed key actions, bus trace output
//   slave.c        I2C1 slave interrupt and INT pin
//   tca8418.c      TCA8418 register model (hardware independent)
//
//*****************************************************************************

#include "board.h"
#include "cli.h"
#include "console.h"
#include "out.h"
#include "slave.h"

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
    slave_init();

    while(1)
    {
        //
        // Greet the host whenever it (re)opens the port.
        //
        if(con_ready() && !bReady)
        {
            out_nl();
            out_str("kbdsim - TCA8418 simulator on I2C 0x34, type help");
            out_nl();
            cli_prompt();
        }
        bReady = con_ready();

        cli_poll();
        slave_poll();
    }
}
