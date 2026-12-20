#!/usr/bin/env python3
"""Protocol edge cases of the engine that the Java test cannot reach:
descriptor passing (SCM_RIGHTS), stray descriptors, malformed requests.
Usage: test_engine_fd.py <engine_host>"""
import os, socket, struct, subprocess, sys, tempfile, time

OP_PING, OP_TEST_FD, OP_FILE_SIZE, OP_KERNEL_DRIVER = 29, 99, 19, 3
fails = 0


def check(c, msg):
    global fails
    if not c:
        fails += 1
        print("FAIL:", msg, file=sys.stderr)


def request(s, op, payload=b"", fds=None):
    body = struct.pack(">i", op) + payload
    msg = struct.pack(">I", len(body)) + body
    if fds:
        socket.send_fds(s, [msg], fds)
    else:
        s.sendall(msg)
    hdr = recv_exact(s, 4)
    (n,) = struct.unpack(">I", hdr)
    data = recv_exact(s, n)
    err, mlen = struct.unpack(">ii", data[:8])
    text = data[8:8 + max(mlen, 0)].decode("utf-8", "replace")
    return err, text, data[8 + max(mlen, 0):]


def recv_exact(s, n):
    b = b""
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c:
            raise EOFError("engine closed the connection")
        b += c
    return b


def open_fds():
    return len(os.listdir("/proc/%d/fd" % proc.pid))


d = tempfile.mkdtemp()
path = os.path.join(d, "e.sock")
proc = subprocess.Popen([sys.argv[1], "--socket", path], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
line = proc.stdout.readline().decode()
check(line.startswith("READY "), "ready line: %r" % line)


def conn():
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(path)
    return s


s = conn()
err, _, p = request(s, OP_PING)
check(err == 0 and struct.unpack(">ii", p)[0] == 1, "ping")
base_fds = open_fds()

with tempfile.TemporaryFile() as f:
    f.write(b"x" * 12345)
    f.flush()
    err, _, p = request(s, OP_TEST_FD, b"", [f.fileno()])
    check(err == 0 and struct.unpack(">q", p)[0] == 12345, "descriptor passed: err=%d" % err)
    # a descriptor nobody asked for is closed, not leaked
    for _ in range(20):
        err, _, _ = request(s, OP_PING, b"", [f.fileno()])
    check(err == 0, "ping with stray fd")
    time.sleep(0.2)
    check(open_fds() == base_fds, "no descriptor leak: %d -> %d" % (base_fds, open_fds()))

err, _, _ = request(s, OP_TEST_FD)
check(err == 9, "missing descriptor -> EBADF (%d)" % err)
err, _, p = request(s, OP_KERNEL_DRIVER, struct.pack(">i", 0))
check(err == 9, "kernel driver without descriptor -> EBADF (%d)" % err)
err, _, p = request(s, OP_FILE_SIZE, struct.pack(">q", 0x0300000100000001))
check(err == 9, "unknown file handle -> EBADF (%d)" % err)
err, _, p = request(s, OP_FILE_SIZE, b"\x01")      # truncated arguments
check(err == 9, "truncated request handled (%d)" % err)
err, msg, _ = request(s, 4242)
check(err == 38, "unknown opcode -> ENOSYS (%d %s)" % (err, msg))

# a bogus length makes the engine drop that connection only
b = conn()
b.sendall(struct.pack(">I", 0xFFFFFFF0))
try:
    b.recv(1)
    dropped = True
except OSError:
    dropped = True
b.close()
check(dropped, "bad length")
b = conn()
b.sendall(struct.pack(">I", 8) + struct.pack(">i", OP_PING))   # 4 bytes missing, then close
b.close()
time.sleep(0.2)
err, _, _ = request(s, OP_PING)
check(err == 0 and proc.poll() is None, "engine still serves after bad clients")

s.close()
proc.terminate()
check(proc.wait(10) == 0, "clean exit on SIGTERM")
print("FD RESULT: OK" if fails == 0 else "FD RESULT: %d FAILURES" % fails, file=sys.stderr)
sys.exit(1 if fails else 0)
