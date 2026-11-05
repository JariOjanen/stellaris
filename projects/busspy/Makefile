# busspy - I2C/SPI bus sniffer for the Stellaris LaunchPad (EK-LM4F120XL)
#
#   make                  build build/busspy.elf/.bin (USB CDC console)
#   make CONSOLE=uart     console on UART0 / ICDI virtual COM port instead
#   make flash            flash with lm4flash (fallback: openocd)
#   make debug            start openocd + gdb
#   make clean

SW      := ../../StellarisWare
TARGET  := busspy
CONSOLE ?= usb

SRCS    := main.c board.c cli.c spy.c out.c format.c \
           sniff_i2c.c sniff_spi.c console_$(CONSOLE).c startup_gcc.c
LDSCRIPT:= link.ld

BUILD   := build
PREFIX  := arm-none-eabi-
CC      := $(PREFIX)gcc
OBJCOPY := $(PREFIX)objcopy
SIZE    := $(PREFIX)size
LM4FLASH:= ../../tools/lm4tools/lm4flash/lm4flash
OPENOCD_CFG := ../../tools/openocd-launchpad.cfg

CPU     := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
DEFS    := -DPART_LM4F120H5QR -DTARGET_IS_BLIZZARD_RA1 -Dgcc
CFLAGS  := $(CPU) $(DEFS) -I. -I$(SW) -O2 -g3 -std=gnu99 -Wall \
           -ffunction-sections -fdata-sections -MMD -MP
LDFLAGS := $(CPU) -T$(LDSCRIPT) -nostartfiles -Wl,--gc-sections \
           -Wl,-Map=$(BUILD)/$(TARGET).map -Wl,--entry=ResetISR --specs=nano.specs

# driverlib and usblib are compiled with the same (hard-float) flags as the
# app and archived, so only the objects that are referenced get linked.
DRVLIB_SRCS := $(wildcard $(SW)/driverlib/*.c)
USBLIB_SRCS := $(wildcard $(SW)/usblib/*.c $(SW)/usblib/device/*.c)

OBJS     := $(patsubst %.c,$(BUILD)/%.o,$(notdir $(SRCS)))
DRV_OBJS := $(patsubst %.c,$(BUILD)/driverlib/%.o,$(notdir $(DRVLIB_SRCS)))
USB_OBJS := $(patsubst $(SW)/usblib/%.c,$(BUILD)/usblib/%.o,$(USBLIB_SRCS))
LIBS     := $(BUILD)/libusb.a $(BUILD)/libdriver.a
vpath %.c $(sort $(dir $(SRCS)))

all: $(BUILD)/$(TARGET).bin

$(BUILD)/%.o: %.c Makefile | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/driverlib/%.o: $(SW)/driverlib/%.c | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Os -c $< -o $@

$(BUILD)/usblib/%.o: $(SW)/usblib/%.c | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Os -w -c $< -o $@

$(BUILD)/libdriver.a: $(DRV_OBJS)
	$(PREFIX)ar rcs $@ $^

$(BUILD)/libusb.a: $(USB_OBJS)
	$(PREFIX)ar rcs $@ $^

# Rebuild the console object when switching CONSOLE=.
$(BUILD)/.console-$(CONSOLE): | $(BUILD)
	@rm -f $(BUILD)/.console-*
	@touch $@

$(BUILD)/$(TARGET).elf: $(OBJS) $(LIBS) $(LDSCRIPT) $(BUILD)/.console-$(CONSOLE)
	$(CC) $(LDFLAGS) $(OBJS) $(LIBS) -o $@
	$(SIZE) $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD):
	@mkdir -p $@

flash: $(BUILD)/$(TARGET).bin
	@if [ -x $(LM4FLASH) ]; then $(LM4FLASH) $<; \
	else openocd -f $(OPENOCD_CFG) -c "program $(BUILD)/$(TARGET).elf verify reset exit"; fi

debug: $(BUILD)/$(TARGET).elf
	openocd -f $(OPENOCD_CFG) & OCD=$$!; \
	gdb -q -ex "target extended-remote :3333" -ex "monitor reset halt" -ex "load" -ex "break main" -ex "continue" $<; \
	kill $$OCD

clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)
.PHONY: all flash debug clean
