# Stellaris LaunchPad (EK-LM4F120XL) dev environment

MCU: LM4F120H5QR — Cortex-M4F @ 80 MHz, 256 KB flash, 32 KB SRAM.

## Layout
- `StellarisWare/` – TI peripheral library (driverlib, usblib, utils, examples in `boards/ek-lm4f120xl/`), mirror of github.com/yuvadm/stellaris
- `tools/lm4tools/` – `lm4flash` flasher (github.com/utzig/lm4tools)
- `tools/openocd-launchpad.cfg` – OpenOCD config for the on-board ICDI debugger
- `projects/hello/` – template project (UART "Hello" + blinking blue LED)
- `projects/busspy/` – I2C/SPI bus sniffer with USB CDC console + PC client (see its README)
- `projects/kbdsim/` – TCA8418 keypad controller simulator (I2C slave at 0x34), keys injected from the console
- `setup.sh` – one-time system setup (packages + udev rule), run with sudo

## One-time setup
    sudo ./setup.sh
    make -C tools/lm4tools/lm4flash

## Usage (in a project dir)
    make          # build -> build/hello.elf, build/hello.bin
    make flash    # flash with lm4flash (or openocd if lm4flash not built)
    make debug    # openocd + gdb, stops at main
    screen /dev/ttyACM0 115200    # UART0 output via the debug USB port

New project: `cp -r projects/hello projects/foo`, change `TARGET`/`SRCS` in the Makefile.

Notes: code is built hard-float (`-mfloat-abi=hard`); driverlib is compiled
per-project with the same flags. `ROM_*` calls use the driverlib in the chip ROM
(`TARGET_IS_BLIZZARD_RA1`). TivaWare (TI's successor) also works for this chip,
treating it as TM4C1233H6PM.
