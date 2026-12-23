#!/usr/bin/env python3
"""Set Passport's clock over USB without toggling reset. Uses macOS serial device without toggling DTR/RTS."""
import argparse
import glob
import re
import time
import os
import select
import termios
import tty

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--port')
parser.add_argument('--status', action='store_true', help='Read clock without changing it')
args = parser.parse_args()
ports = glob.glob('/dev/cu.usbmodem*')
if not args.port and len(ports) != 1:
    parser.error('Connect and wake one Passport, or specify --port')
port = args.port or ports[0]
fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
try:
    tty.setraw(fd)
    attrs = termios.tcgetattr(fd)
    attrs[2] &= ~termios.HUPCL
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIFLUSH)
    epoch = int(time.time())
    command = 'TIME?' if args.status else f'SET_TIME {epoch}'
    os.write(fd, (command + '\n').encode())
    deadline = time.monotonic() + 10
    data = b''
    pattern = rb'USB_TIME_STATUS epoch=(\d+) valid=(\d)' if args.status else rb'USB_TIME_OK epoch=(\d+)'
    while time.monotonic() < deadline:
        if not select.select([fd], [], [], 0.2)[0]:
            continue
        data = (data + os.read(fd, 1024))[-8192:]
        match = re.search(pattern, data)
        if match:
            received = int(match[1])
            if not args.status and received != epoch:
                raise SystemExit('Clock acknowledgement mismatch')
            print(port, match[0].decode(), time.strftime('%Y-%m-%d %H:%M:%S %Z', time.localtime(received)))
            break
    else:
        raise SystemExit('No acknowledgement. Wake Passport and check firmware/USB connection.')

finally:
    os.close(fd)
