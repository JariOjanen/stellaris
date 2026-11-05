# busspy – I2C / SPI bus sniffer for the Stellaris LaunchPad

Passive bus sniffer in the spirit of the Bus Pirate sniffers. It listens to
an I2C or SPI bus and prints the traffic as text over a USB serial port.
It never drives the bus.

- **I2C**: up to 100 kHz (standard mode). Software decoder on GPIO edge interrupts.
- **SPI**: SCLK up to 6.67 MHz (SysClk/12, the SSI slave limit at 80 MHz).
  Two SSI peripherals in receive-only slave mode, with uDMA into RAM.
- **Console**: USB CDC on the LaunchPad **DEVICE** port (default), or UART0
  through the ICDI debug port (`make CONSOLE=uart`).
- **Modes**: `live` streams while capturing. `capture` fills RAM (8 KB SPI per
  direction, 8192 I2C events) and is then printed with `dump`.

## Wiring (EK-LM4F120XL)

Connect GND to the target's ground. All signals are 3.3 V only.

| Bus | Signal | LaunchPad pin(s)                  |
|-----|--------|-----------------------------------|
| I2C | SCL    | PE4 (J1.5)                        |
| I2C | SDA    | PE5 (J1.6)                        |
| SPI | SCLK   | PA2 (J2.10) **and** PB4 (J1.7)    |
| SPI | CS     | PA3 (J2.9), PB5 (J1.2) **and** PC4 (J4.4) |
| SPI | MOSI   | PA4 (J2.8)                        |
| SPI | MISO   | PB6 (J2.7)                        |

SCLK and CS each go to several pins:

- SSI0 receives MOSI and SSI2 receives MISO, and both need the clock and CS.
- PC4 is a plain GPIO that detects CS release, which gives the `[ ]` frame markers.

If the bus has no CS, tie PA3 and PB5 to GND and leave PC4 unconnected. The
data is still captured, but without framing.

On the LaunchPad PB6 is connected to PD0 through R9. The firmware keeps PD0
as an input.

LEDs: green means capturing, red means data was lost (overflow).

## Build and flash

    make                 # USB CDC console (default)
    make CONSOLE=uart    # console on the ICDI virtual COM port, 115200
    make flash
    make -C test         # host unit tests for the I2C and SPI decoders

With the USB console, plug a second cable into the **DEVICE** micro-USB port.
The sniffer then appears as `/dev/ttyACMx` with VID:PID `1cbe:0002`.

On Fedora, ModemManager may probe new ACM ports. If the first seconds look
garbled, add this udev rule:

    ATTRS{idVendor}=="1cbe", ATTRS{idProduct}=="0002", ENV{ID_MM_DEVICE_IGNORE}="1"

## Usage

### Host client (`host/busspy.py`, standard library only)

    host/busspy.py live i2c                       # stream until Ctrl-C
    host/busspy.py live spi --mode 0 -o spi.txt   # also save to a file
    host/busspy.py capture spi --mode 3 -t 2      # capture 2 s or until full, then dump
    host/busspy.py capture i2c -o cap.txt         # capture until Enter or full
    host/busspy.py dump                           # print the last capture again
    host/busspy.py cmd status
    host/busspy.py term                           # interactive terminal, Ctrl-] quits

The client finds the port automatically. Use `-p /dev/ttyACMx` to choose it.

### Any terminal

Run `picocom /dev/ttyACM1` (or screen or minicom), then type `help`:

    bus i2c|spi      select bus
    set mode 0-3     SPI mode (CPOL/CPHA)
    set sph1 0|1     SPI: sample SPH=0 modes as SPH=1 (default 1, see below)
    info             settings and wiring
    live             stream traffic, any key stops
    capture          capture to RAM until full or `stop`
    stop / dump / status

The output ends with `#END` after `dump` and after `live`.

### Output format (Bus Pirate style)

    I2C:  [0xA0+ 0x10+[0xA1+ 0x55+ 0x66-]
          [ START / repeated START   ] STOP   + ACK   - NACK
    SPI:  [0x9F(0xFF) 0x00(0xEF) 0x00(0x40)]
          [ ] CS asserted / released, MOSI(MISO)
    !OVERFLOW   data was lost here (live mode could not keep up)

## Software structure

    board.[ch]        clock (80 MHz), SysTick, LEDs, all pin assignments
    console.h         byte I/O interface
      console_usb.c   USB CDC ACM (usblib)
      console_uart.c  UART0, interrupt driven
    out.[ch]          printf-free text output
    cli.[ch]          line editor and command table
    spy.[ch]          application state: select bus, live / capture / dump
    sniffer.h         sniffer interface (sniffer_t) and the bus-independent event
    format.[ch]       event -> text
    sniff_i2c.c       I2C sniffer
    sniff_spi.c       SPI sniffer
    host/busspy.py    PC client
    test/             host tests: real decoder code against mocked registers / uDMA

To add a bus (for example UART or 1-Wire), implement a `sniffer_t` that produces
`spy_event_t`s and add it to the list in `spy.c`. Formatting, the CLI and the
client then work unchanged.

## How it works

### I2C

The LM4F I2C peripheral only sees transfers addressed to itself, so it cannot
sniff. SCL and SDA are therefore on one GPIO port, with the highest-priority
interrupt:

- On an SCL rising edge, one SDA bit is sampled. After 9 bits the byte and its
  ACK bit are stored.
- An SDA edge while SCL is high is a START (falling) or a STOP (rising).

At 100 kHz an SCL period is 800 CPU cycles. The handler reads the edge flags,
then the pins, then the flags again. If SCL rose in between, an SDA change
made just before that rise is not mistaken for a START or STOP. Bits seen
before the first START are ignored, so a capture that begins mid-transfer
stays aligned.

### SPI

The Bus Pirate approach is used: two hardware SPI ports run as slaves on the
same clock and CS, one listening to MOSI and one to MISO. Their TX pins are
not muxed, so the sniffer cannot drive the bus.

- Each RX FIFO is drained by its own uDMA channel in ping-pong mode, in
  1 KB blocks, into a ring of 8 blocks. Byte *i* of the MOSI buffer pairs with
  byte *i* of the MISO buffer.
- On a CS rising edge (PC4), the current uDMA write position is recorded as a
  frame boundary.

In SPH=0 modes (0 and 2) the TI SSI slave expects CS to toggle between bytes,
and most devices do not do that. A receive-only sniffer only needs the right
sampling edge, so by default mode 0 is captured as mode 3 and mode 2 as
mode 1, which sample on the same edge. Use `set sph1 0` to get the literal
mode.

## Status / limitations

- The firmware builds and the decoders pass the host tests in `test/`. It has
  **not been verified on hardware** yet. Check these first:
  - The SPH=1 trick for SPI modes 0 and 2.
  - The maximum SPI clock (6.67 MHz in theory).
  - Live I2C streaming at full 100 kHz bus load.
- I2C at 400 kHz may work but is not guaranteed. For 400 kHz and above, other
  sniffers use hardware assistance (RP2040 PIO, CPLD or FPGA).
- SPI: if a new frame starts within about 1 µs of the previous CS release,
  the boundary can land a byte late.
- The UART console (115200) is too slow for live streaming of a busy bus. Use
  capture + dump, or the USB console.

## Research notes / sources

- **Bus Pirate I2C/SPI sniffers.** Output uses `[ ] + -`. The BP5 I2C sniffer
  is based on pico-i2c-sniff (RP2040 PIO). The SPI sniffer is in hardware, and
  it aborts if it cannot keep up.
  [docs.buspirate.com](https://docs.buspirate.com/docs/command-reference/),
  [forum](https://forum.buspirate.com/t/i2c-sniffing-bp3-backwards-compatibility/1054),
  [pyBusPirateLite](https://pybuspiratelite.readthedocs.io/en/latest/pyBusPirateLite.html)
- **GPIO interrupt I2C sniffers.** SCL rising samples SDA, and an SDA edge
  with SCL high is START or STOP. This is fine at 100 kHz, while 400 kHz
  needs reactions under about 1.5 µs.
  [Donwulff/I2C-sniffer](https://github.com/Donwulff/I2C-sniffer),
  [jjsch-dev/pico_i2c_sniffer](https://github.com/jjsch-dev/pico_i2c_sniffer),
  [NXP S32K forum](https://community.nxp.com/t5/S32K/NXP-S32K148-I2C-Sniffer/m-p/1644724)
- **TI SSI slave.** SSIClk must be ≤ SysClk/12. With SPH=0 the slave needs
  Fss pulsed between words, and SOD (slave output disable) is SSICR1 bit 3.
  [TI E2E: TM4C SPI slave](https://e2e.ti.com/support/microcontrollers/arm-based-microcontrollers-group/arm-based-microcontrollers/f/arm-based-microcontrollers-forum/726168/tm4c123gh6pm-spi-slave-on-tm4c123gxl-launchpad),
  [MSP432E SSI (same IP)](https://ti.com/document-viewer/lit/html/SLAU723A/ssinfss-function-t505453833),
  [two SSI + uDMA ping-pong](https://e2e.ti.com/support/microcontrollers/arm-based-microcontrollers-group/arm-based-microcontrollers/f/arm-based-microcontrollers-forum/629155/ccs-tm4c123gh6pm-two-ssi-modules-with-udma-in-ping-pong-mode)
