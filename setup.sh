#!/bin/bash
# One-time system setup for Stellaris LaunchPad (EK-LM4F120XL) development on Fedora.
# Run with: sudo ./setup.sh
set -e

# newlib = C library for arm-none-eabi; libusb1-devel needed to build lm4flash.
# gcc, binutils, openocd and gdb (multi-arch on Fedora) are already installed.
dnf install -y arm-none-eabi-gcc-cs arm-none-eabi-gcc-cs-c++ arm-none-eabi-binutils-cs \
    arm-none-eabi-newlib openocd gdb libusb1-devel pkgconf-pkg-config

# Let normal users access the on-board ICDI debugger (VID:PID 1cbe:00fd).
cat > /etc/udev/rules.d/99-stellaris-launchpad.rules <<'RULES'
SUBSYSTEM=="usb", ATTRS{idVendor}=="1cbe", ATTRS{idProduct}=="00fd", MODE="0666", TAG+="uaccess"
RULES
udevadm control --reload-rules
udevadm trigger

echo "Done. Replug the LaunchPad (DEBUG USB port, power switch on DEBUG)."
