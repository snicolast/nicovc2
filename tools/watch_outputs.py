"""Shows what GUN OUTPUTS sends (MAME network outputs, TCP 127.0.0.1:8000), as Hook Of The
Reaper or QMamehook would receive it: a line per change, with the time since it connected.

Usage: python tools/watch_outputs.py [port]
Turn GUN OUTPUTS on in OPTIONS > CONTROLS first; the script waits for the game.
Only one program can hold a COM port: close Hook Of The Reaper while watching if it is not needed.
"""
import socket
import sys
import time

port = int(sys.argv[1]) if len(sys.argv) > 1 else 8000
print("waiting for the game on 127.0.0.1:%d ..." % port)
while True:
    try:
        s = socket.create_connection(("127.0.0.1", port))
        break
    except OSError:
        time.sleep(0.5)
start = time.time()
buf = b""
while True:
    data = s.recv(4096)
    if not data:
        print("the game closed the connection")
        break
    buf += data
    while b"\r" in buf:
        line, buf = buf.split(b"\r", 1)
        print("%8.2f  %s" % (time.time() - start, line.decode(errors="replace")))
