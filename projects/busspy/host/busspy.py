#!/usr/bin/env python3
"""busspy host client - drive the LaunchPad I2C/SPI sniffer from a PC.

No dependencies beyond the Python standard library (Linux/macOS termios).

Examples:
  busspy.py term                         interactive terminal (Ctrl-] quits)
  busspy.py live i2c                     stream I2C traffic until Ctrl-C
  busspy.py live spi --mode 3 -o spi.txt
  busspy.py capture spi -t 2 -o cap.txt  capture 2 s (or until full), dump
  busspy.py capture i2c                  capture until Enter / full, dump
  busspy.py dump                         dump the last capture again
  busspy.py cmd status                   run one firmware command

The port is auto-detected (busspy USB CDC 1cbe:0002, else the LaunchPad
ICDI virtual COM port 1cbe:00fd for the CONSOLE=uart build); use -p to
override.
"""

import argparse
import glob
import os
import select
import sys
import termios
import time
import tty

PROMPT = b"\r\n> "
END = b"#END\r\n"
END_PROMPT = b"> "          # the prompt that directly follows END

# (vendor, product) in order of preference.
KNOWN_IDS = [("1cbe", "0002"), ("1cbe", "00fd")]


def find_port():
    """Return the /dev path of the first known LaunchPad tty, or None."""
    found = {}
    for tty_dir in glob.glob("/sys/class/tty/ttyACM*"):
        dev = os.path.realpath(os.path.join(tty_dir, "device"))
        # device -> USB interface; idVendor lives on the parent USB device.
        for path in (dev, os.path.dirname(dev)):
            try:
                with open(os.path.join(path, "idVendor")) as f:
                    vid = f.read().strip()
                with open(os.path.join(path, "idProduct")) as f:
                    pid = f.read().strip()
            except OSError:
                continue
            found.setdefault((vid, pid), "/dev/" + os.path.basename(tty_dir))
            break
    for ident in KNOWN_IDS:
        if ident in found:
            return found[ident]
    return None


class Port:
    """Minimal raw serial port on top of termios."""

    def __init__(self, path, baud=115200):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
        tty.setraw(self.fd)
        attrs = termios.tcgetattr(self.fd)
        speed = getattr(termios, "B%d" % baud)
        attrs[4] = attrs[5] = speed
        attrs[2] |= termios.CLOCAL | termios.CREAD
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.pending = b""          # read past the last marker

    def close(self):
        os.close(self.fd)

    def write(self, data):
        if isinstance(data, str):
            data = data.encode()
        while data:
            n = os.write(self.fd, data)
            data = data[n:]

    def read(self, timeout):
        """Return available bytes, waiting at most timeout seconds."""
        if self.pending:
            data, self.pending = self.pending, b""
            return data
        ready, _, _ = select.select([self.fd], [], [], timeout)
        if not ready:
            return b""
        return os.read(self.fd, 4096)

    def read_until(self, marker, timeout=5.0, sink=None):
        """Read until marker; return everything before it.

        If sink is given, data is passed to it as it arrives (minus the
        marker) instead of being accumulated.
        """
        buf = b""
        deadline = time.monotonic() + timeout
        while True:
            idx = buf.find(marker)
            if idx >= 0:
                self.pending = buf[idx + len(marker):] + self.pending
                if sink:
                    sink(buf[:idx])
                    return b""
                return buf[:idx]
            if sink and len(buf) > len(marker):
                # Keep a tail that might hold the start of the marker.
                keep = len(marker) - 1
                sink(buf[:-keep])
                buf = buf[-keep:]
            left = deadline - time.monotonic()
            if left <= 0:
                raise TimeoutError("timeout waiting for %r" % marker)
            chunk = self.read(min(left, 0.2))
            if chunk:
                deadline = time.monotonic() + timeout
                buf += chunk


class Spy:
    """Firmware command wrapper."""

    def __init__(self, port):
        self.port = port

    def sync(self):
        """Get to a fresh prompt whatever state the firmware is in."""
        # Any key stops live mode; Ctrl-C clears a half typed line.
        self.port.write(b"\x03")
        time.sleep(0.2)
        self.port.write(b"\x03")
        self.port.read_until(PROMPT, timeout=3.0)
        # Drain anything left (e.g. a second prompt).
        while self.port.read(0.1):
            pass

    def command(self, line, timeout=5.0):
        """Run a command, return its output without the echo and prompt."""
        self.port.write(line + "\r")
        out = self.port.read_until(PROMPT, timeout=timeout)
        # First line is our own echo.
        _, _, rest = out.partition(b"\r\n")
        rest = rest.decode(errors="replace").strip()
        return rest + "\n" if rest else ""

    def configure(self, args):
        for line in ["bus " + args.bus] + settings(args):
            out = self.command(line)
            if "usage" in out or "bad" in out or "unknown" in out:
                raise SystemExit("firmware rejected %r: %s" % (line, out.strip()))
            sys.stderr.write(out)

    def dump(self, sink):
        self.port.write("dump\r")
        self.port.read_until(b"\r\n", timeout=2.0)       # echo
        self.port.read_until(END, timeout=10.0, sink=sink)
        self.port.read_until(END_PROMPT, timeout=2.0)


def settings(args):
    lines = []
    if getattr(args, "mode", None) is not None:
        lines.append("set mode %d" % args.mode)
    if getattr(args, "sph1", None) is not None:
        lines.append("set sph1 %d" % args.sph1)
    return lines


def make_sink(path):
    """Return (sink, close): writes text to stdout and optionally a file."""
    out = open(path, "wb") if path else None

    def sink(data):
        sys.stdout.buffer.write(data)
        sys.stdout.buffer.flush()
        if out:
            out.write(data)

    def close():
        if out:
            out.close()
            sys.stderr.write("saved to %s\n" % path)

    return sink, close


def cmd_term(port, args):
    """Transparent terminal; Ctrl-] exits."""
    sys.stderr.write("connected, Ctrl-] to quit\r\n")
    stdin = sys.stdin.fileno()
    old = termios.tcgetattr(stdin)
    tty.setraw(stdin)
    try:
        port.write("\r")
        while True:
            ready, _, _ = select.select([stdin, port.fd], [], [])
            if port.fd in ready:
                data = os.read(port.fd, 4096)
                if not data:
                    break
                os.write(sys.stdout.fileno(), data)
            if stdin in ready:
                data = os.read(stdin, 64)
                if b"\x1d" in data:
                    break
                port.write(data)
    finally:
        termios.tcsetattr(stdin, termios.TCSADRAIN, old)
        sys.stderr.write("\n")


def cmd_live(port, args):
    spy = Spy(port)
    spy.sync()
    spy.configure(args)
    sink, close = make_sink(args.output)
    port.write("live\r")
    port.read_until(b"stop\r\n", timeout=2.0)            # echo + banner
    sys.stderr.write("streaming, Ctrl-C to stop\n")
    try:
        while True:
            data = port.read(0.2)
            if data:
                sink(data)
    except KeyboardInterrupt:
        pass
    port.write(b" ")
    port.read_until(END, timeout=5.0, sink=sink)
    port.read_until(END_PROMPT, timeout=2.0)
    close()


def cmd_capture(port, args):
    spy = Spy(port)
    spy.sync()
    spy.configure(args)
    sys.stderr.write(spy.command("capture"))

    stop_at = time.monotonic() + args.time if args.time else None
    if stop_at:
        sys.stderr.write("capturing for %g s (Ctrl-C to stop early)\n" % args.time)
    else:
        sys.stderr.write("capturing, press Enter (or Ctrl-C) to stop\n")

    buf = b""
    watch_stdin = not stop_at
    try:
        while b"capture full" not in buf:
            if stop_at and time.monotonic() >= stop_at:
                break
            fds = [port.fd] + ([sys.stdin.fileno()] if watch_stdin else [])
            ready, _, _ = select.select(fds, [], [], 0.1)
            if port.fd in ready:
                buf += port.read(0)
            if sys.stdin.fileno() in ready:
                if sys.stdin.readline():
                    break
                watch_stdin = False     # stdin closed: wait for full
    except KeyboardInterrupt:
        pass

    if b"capture full" in buf:
        sys.stderr.write("buffer full\n")
        port.pending = buf.split(b"capture full", 1)[1]
        port.read_until(PROMPT, timeout=2.0)
    else:
        sys.stderr.write(spy.command("stop"))

    sink, close = make_sink(args.output)
    spy.dump(sink)
    close()
    sys.stderr.write(spy.command("status"))


def cmd_dump(port, args):
    spy = Spy(port)
    spy.sync()
    sink, close = make_sink(args.output)
    spy.dump(sink)
    close()


def cmd_cmd(port, args):
    spy = Spy(port)
    spy.sync()
    sys.stdout.write(spy.command(" ".join(args.words), timeout=10.0))


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-p", "--port", help="serial device (default: auto-detect)")
    ap.add_argument("-b", "--baud", type=int, default=115200,
                    help="baud rate for the CONSOLE=uart build (default 115200)")
    sub = ap.add_subparsers(dest="action", required=True)

    sub.add_parser("term", help="interactive terminal")

    def bus_args(p):
        p.add_argument("bus", choices=["i2c", "spi"])
        p.add_argument("--mode", type=int, choices=range(4), help="SPI mode 0-3")
        p.add_argument("--sph1", type=int, choices=[0, 1],
                       help="capture SPI modes 0/2 as SPH=1 modes (default 1)")
        p.add_argument("-o", "--output", help="also write traffic to this file")

    p = sub.add_parser("live", help="stream traffic until Ctrl-C")
    bus_args(p)
    p = sub.add_parser("capture", help="capture to device RAM, then dump")
    bus_args(p)
    p.add_argument("-t", "--time", type=float, help="capture time in seconds")
    p = sub.add_parser("dump", help="dump the last capture")
    p.add_argument("-o", "--output", help="also write traffic to this file")
    p = sub.add_parser("cmd", help="run one firmware command")
    p.add_argument("words", nargs="+")

    args = ap.parse_args()
    path = args.port or find_port()
    if not path:
        raise SystemExit("no LaunchPad found, use -p /dev/ttyACMx")

    port = Port(path, args.baud)
    try:
        {"term": cmd_term, "live": cmd_live, "capture": cmd_capture,
         "dump": cmd_dump, "cmd": cmd_cmd}[args.action](port, args)
    except TimeoutError as e:
        raise SystemExit("%s: %s" % (path, e))
    except BrokenPipeError:
        # Output piped into e.g. head: stop quietly.
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
    finally:
        port.close()


if __name__ == "__main__":
    main()
