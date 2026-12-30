"""Reads the board's USB console. usage: monitor.py PORT [SECONDS] [TEXT TO SEND]"""
import os, select, sys, termios, time, tty
port, secs = sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 1e9
end = time.time() + secs
fd = None
while time.time() < end:
    try:
        if fd is None:
            fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            tty.setraw(fd)
            if len(sys.argv) > 3:
                os.write(fd, sys.argv[3].encode() + b"\n")
        if select.select([fd], [], [], 0.2)[0]:
            d = os.read(fd, 4096)
            if d:
                sys.stdout.buffer.write(d)
                sys.stdout.flush()
    except OSError:
        if fd is not None:
            os.close(fd)
            fd = None
        time.sleep(0.1)
