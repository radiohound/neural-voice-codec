# Reads the Nucleo's serial port until "done". Usage: python3 readlog.py /dev/cu.usbmodemXXXX log.txt
import os, sys, termios, time, select
fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
a = termios.tcgetattr(fd); a[0] = a[1] = a[3] = 0; a[2] = termios.CS8 | termios.CLOCAL | termios.CREAD; a[4] = a[5] = termios.B115200
termios.tcsetattr(fd, termios.TCSANOW, a)
time.sleep(.2); termios.tcflush(fd, termios.TCIFLUSH)
buf = b""; end = time.time() + 300
while time.time() < end and b"done\r\n" not in buf.partition(b"== ")[2]:
    if select.select([fd], [], [], 1)[0]:
        d = os.read(fd, 4096); buf += d
        open(sys.argv[2], "wb").write(buf)
print(buf.decode(errors="replace"))
