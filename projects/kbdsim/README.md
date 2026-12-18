# kbdsim – TCA8418 keypad controller simulator for the Stellaris LaunchPad

The LaunchPad acts as a TI TCA8418 keypad scan controller on I2C (address
0x35) and drives the INT line. You inject key presses from a serial console.
Use it to test `fw/components/esp_tca8418` and `dal_keypad` without a real
keypad.

## Wiring (EK-LM4F120XL)

Connect GND to the target's ground. All signals are 3.3 V only.

| Signal | LaunchPad pin | Notes                                          |
|--------|---------------|------------------------------------------------|
| SCL    | PA6 (J1.9)    | I2C1 slave                                     |
| SDA    | PA7 (J1.10)   | I2C1 slave                                     |
| INT    | PA5 (J1.8)    | open drain, active low, weak pull-up enabled   |
| ADM    | PB4 (J1.7)    | admin button, open drain, active low, weak pull-up |
| RST    | PB5 (J1.2)    | DUT reset, open drain, active low, weak pull-up |

The internal pull-ups on SCL and SDA are weak (about 20 kΩ). Use real
pull-ups on the bus (4.7 kΩ) above 100 kHz.

LEDs: blue = INT asserted, green = I2C access, red = FIFO overflow (cleared by `reset`).

## Build and flash

    make                 # USB CDC console on the DEVICE port (default)
    make CONSOLE=uart    # console on the ICDI virtual COM port, 115200
    make flash
    make -C test         # host tests of the register model

## Console

Run `picocom /dev/ttyACM1` (or screen or minicom), then type `help`:

    press ROW COL       key down (row 0-7, col 0-9)
    release ROW COL     key up
    tap ROW COL [MS]    press, release after MS (default 100)
    type KEYS [MS]      tap keys by label, e.g. `type 1234V`
    keymap              show the labels used by type
    gpi PIN 0|1         drive a GPI pin (R0-R7, C0-C9)
    int [on|off]        hold INT low regardless of the model / follow it again
    adm [on|off]        press (pull low) / release the device admin button
    rst [MS]            pull DUT reset low for MS ms (default 100), then release
    regs                dump the registers
    trace on|off        log every I2C register read / write
    reset               power-on reset of the registers
    status              INT, CFG, INT_STAT, FIFO count, bus counters, reset cause

The greeting (printed whenever the host opens the port) and `status` include
why the LaunchPad last reset and how long ago:

    reset cause: brown-out (RESC 0x04), up 12 s

The causes are `power-on`, `brown-out`, `pin`, `software`, `watchdog0`,
`watchdog1` and `osc-fail`, joined with `+`. `board_init()` reads RESC
first and then clears it, so each reset reports only its own cause. While
kbdsim restarts, its I2C slave does not answer: the board sees its keypad
controller NACK. The bench (`kbdsim_keypad.py`) turns a reset-cause line
with a small uptime into a `restarted` warning.

`type` uses the 5x3 keymap from `dal_keypad.cpp` (`1 2 3 / 4 5 6 / 7 8 9 /
X 0 V / S`). Ctrl-C drops queued taps.

Example session with the ESP32 running `dal_keypad`:

    > trace on
    > type 5
    key R1C1 press (code 12)
    key R1C1 release (code 12)
    i2c R 0x03 -> 0x02  KEY_LCK_EC
    i2c R 0x04 -> 0x8C  KEY_EVENT_A
    i2c R 0x04 -> 0x0C  KEY_EVENT_A
    i2c W 0x02 <- 0x1F  INT_STAT

## Implemented registers

The model in `tca8418.c` follows the datasheet (SCPS215). It has no
hardware dependencies and the host tests build it natively.

| Addr      | Register              | Behavior                                                 |
|-----------|-----------------------|----------------------------------------------------------|
| 0x01      | CFG                   | AI, GPI_E_CFG (stored), OVR_FLOW_M, INT_CFG (stored), OVR_FLOW_IEN, K_LCK_IEN, GPI_IEN, KE_IEN |
| 0x02      | INT_STAT              | K_INT, GPI_INT, K_LCK_INT, OVR_FLOW_INT; write 1 clears  |
| 0x03      | KEY_LCK_EC            | KEC[3:0] = FIFO count, K_LCK_EN writable                 |
| 0x04-0x0D | KEY_EVENT_A..J        | 10 deep FIFO; reading A pops, B..J show next entries, 0 when empty |
| 0x0E-0x10 | KP_LCK_TIMER, UNLOCK1/2 | unlock key sequence; the timers are only stored        |
| 0x11-0x13 | GPIO_INT_STAT1..3     | set by GPI edges, cleared by reading                     |
| 0x14-0x16 | GPIO_DAT_STAT1..3     | pin levels (outputs read back GPIO_DAT_OUT)              |
| 0x17-0x2E | DAT_OUT, INT_EN, KP_GPIO, GPI_EM, DIR, INT_LVL, DEBOUNCE_DIS, PULL | read/write; KP_GPIO, GPI_EM, DIR, INT_EN and INT_LVL take effect |

- Key event code = row × 10 + col + 1 (1..80), bit 7 = press. GPI events in
  the FIFO are 97 + pin (R0..R7 = 97..104, C0..C9 = 105..114).
- A key exists only if its row and column are set in KP_GPIO1..3.
  `press` reports an error for other keys.
- When the FIFO is full, OVR_FLOW_INT is set. The new event is dropped, or
  it pushes out the oldest event when OVR_FLOW_M = 1.
- INT is asserted while an INT_STAT bit is set whose CFG enable bit is set,
  or while `int on` holds it. `int on` does not touch the registers, so the
  target sees INT low with nothing in INT_STAT or the FIFO (a wake from deep
  sleep with no key event). `int` alone prints the state; `reset` keeps it.
- With CFG.AI the register address increments after each byte (wraps
  0x2E → 0x00). Without AI it stays, so repeated reads of KEY_EVENT_A drain
  the FIFO.

Not simulated: debounce, the key lock timers, Ctrl-Alt-Del (CAD_INT), and
the INT_CFG 50 µs deassert.

## Things the simulator reveals in `esp_tca8418`

Compared with the datasheet, the driver has these mismatches. The real chip
behaves the same way as the simulator here:

- **CFG bit names are wrong.** `CFG_KE_EN` (0x80) is really AI, and
  `CFG_KE_IEN` (0x08) is really OVR_FLOW_IEN. So `init()` writes 0x88, which
  means auto-increment plus overflow IRQ, and **no** key event interrupt. INT
  only works after `enableInterrupts()` writes CFG = 0x01 (KE_IEN). That
  write also turns AI off again.
- **The unlock registers are wrong.** `REG_UNLOCK1/2` = 0x0A/0x0B are
  KEY_EVENT_G/H, which are read-only. The real UNLOCK1/2 are 0x0F/0x10. The
  keypad is not locked after reset, so the writes are simply ignored.
- `DEFAULT_ADDR_7BIT` is 0x1A, but the TCA8418 is at 0x34 (7-bit).
  `dal_keypad` passes 0x34, so this has no effect.
- `configure_keypad()` sets GPIO_DIR and `enableInterrupts()` sets
  GPIO_INT_EN on the keypad pins. Both have no effect on pins in keypad mode.

## Software structure

    board.[ch]        clock (80 MHz), SysTick, LEDs, pin assignments
    console.h         byte I/O interface (console_usb.c / console_uart.c, as in busspy)
    out.[ch]          printf-free text output
    cli.[ch]          commands, timed key queue, trace printing
    slave.[ch]        I2C1 slave interrupt, INT pin, trace log
    tca8418.[ch]      register model
    test/             host test: replays the esp_tca8418 driver's bus traffic

The LM4F I2C slave stretches SCL until the interrupt reads or writes the data
register. The model therefore runs in the interrupt at any bus speed. The
main loop masks the I2C interrupt while it injects keys.

## Status

The firmware builds (USB and UART consoles), and the model passes the host
tests. It runs on the HIL bench (`~/source/bench`) as the main board's keypad
controller at 0x35, where the board's `dal_keypad` reads it through repeated-START
register reads.
