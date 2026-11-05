//*****************************************************************************
//
// tca8418.h - Register model of the TI TCA8418 keypad scan controller.
//
// Pure logic, no hardware access: the I2C slave glue (slave.c) feeds bus
// bytes in, the CLI injects key presses and GPI levels.  Built natively by
// the host tests in test/.
//
// Pins are numbered 0..17: 0..7 = R0..R7, 8..17 = C0..C9.  This is also the
// bit order of the 3-byte register banks (bank 1 = R0..R7, bank 2 = C0..C7,
// bank 3 bits 0..1 = C8..C9).
//
// Not simulated: debounce, the key lock timers (KP_LCK_TIMER is storage
// only), Ctrl-Alt-Del detection (CAD_INT) and the INT_CFG 50 us deassert.
//
//*****************************************************************************

#ifndef __TCA8418_H__
#define __TCA8418_H__

#include <stdint.h>

//
// Registers (datasheet SCPS215).
//
#define TCA_CFG             0x01
#define TCA_INT_STAT        0x02
#define TCA_KEY_LCK_EC      0x03
#define TCA_KEY_EVENT_A     0x04    // ..0x0D KEY_EVENT_J, reading A pops
#define TCA_KEY_EVENT_J     0x0D
#define TCA_KP_LCK_TIMER    0x0E
#define TCA_UNLOCK1         0x0F
#define TCA_UNLOCK2         0x10
#define TCA_GPIO_INT_STAT1  0x11    // read clears
#define TCA_GPIO_DAT_STAT1  0x14    // read only, pin levels
#define TCA_GPIO_DAT_OUT1   0x17
#define TCA_GPIO_INT_EN1    0x1A
#define TCA_KP_GPIO1        0x1D    // 1 = pin is part of the key matrix
#define TCA_GPI_EM1         0x20    // 1 = GPI events go to the FIFO
#define TCA_GPIO_DIR1       0x23    // 1 = output
#define TCA_GPIO_INT_LVL1   0x26    // 0 = low / falling, 1 = high / rising
#define TCA_DEBOUNCE_DIS1   0x29
#define TCA_GPIO_PULL1      0x2C    // 0 = pull-up enabled
#define TCA_NUM_REGS        0x2F

//
// CFG bits.
//
#define TCA_CFG_KE_IEN      0x01
#define TCA_CFG_GPI_IEN     0x02
#define TCA_CFG_K_LCK_IEN   0x04
#define TCA_CFG_OVR_FLOW_IEN 0x08
#define TCA_CFG_INT_CFG     0x10
#define TCA_CFG_OVR_FLOW_M  0x20
#define TCA_CFG_GPI_E_CFG   0x40
#define TCA_CFG_AI          0x80

//
// INT_STAT bits, write 1 to clear.
//
#define TCA_INT_K           0x01
#define TCA_INT_GPI         0x02
#define TCA_INT_K_LCK       0x04
#define TCA_INT_OVR_FLOW    0x08
#define TCA_INT_CAD         0x10

//
// KEY_LCK_EC bits.
//
#define TCA_EC_KEC_M        0x0F
#define TCA_EC_LCK1         0x10
#define TCA_EC_LCK2         0x20
#define TCA_EC_K_LCK_EN     0x40

#define TCA_FIFO_SIZE       10
#define TCA_NUM_PINS        18
#define TCA_ROWS            8
#define TCA_COLS            10
#define TCA_EV_PRESS        0x80
#define TCA_GPI_CODE_BASE   97

//
// Return values of tca_key() / tca_gpi().
//
#define TCA_OK              0
#define TCA_ERR_RANGE       -1      // no such row / column / pin
#define TCA_ERR_NOT_KEYPAD  -2      // key: row or column not set in KP_GPIO
#define TCA_ERR_KEYPAD      -3      // gpi: pin is in keypad mode
#define TCA_ERR_LOCKED      -4      // key: keypad locked, event not stored
#define TCA_ERR_OVERFLOW    -5      // FIFO full, event dropped / oldest lost

//
// Power-on reset state.
//
void tca_reset(void);

//
// I2C bus side.  A write transfer is a register address byte followed by
// data bytes; a read transfer continues from the current address.  The
// address auto-increments only when CFG.AI is set.
//
void tca_bus_write(uint8_t ucByte, int bFirst);
uint8_t tca_bus_read(void);
uint8_t tca_bus_addr(void);

//
// Register access with the same side effects as the bus (pops the FIFO,
// clears status bits, ...).
//
uint8_t tca_read(uint8_t ucReg);
void tca_write(uint8_t ucReg, uint8_t ucValue);

//
// Register value without side effects, for dumps.
//
uint8_t tca_peek(uint8_t ucReg);

//
// Key matrix: press (bPressed=1) or release a key, row 0..7, column 0..9.
// The event code is row * 10 + column + 1.
//
int tca_key(uint32_t ulRow, uint32_t ulCol, int bPressed);

//
// Drive a GPIO/GPI pin (0..17) to a level seen by the chip.
//
int tca_gpi(uint32_t ulPin, int bLevel);

//
// Non-zero while the INT output is asserted (active low on the pin).
//
int tca_int(void);

#endif // __TCA8418_H__
