#!/usr/bin/env python3
"""Minimal read-only Wayland wire-protocol probe.

Lists the compositor's globals (interface, version) and, when available,
queries zwp_linux_dmabuf_v1 default feedback (main device + tranches) and the
wp_presentation clock. Creates no surfaces; disconnects immediately.
"""
import array
import os
import socket
import struct
import sys

def pad(n):
    return (n + 3) & ~3

def enc_uint(v):
    return struct.pack("<I", v)

def enc_str(s):
    b = s.encode() + b"\0"
    return struct.pack("<I", len(b)) + b + b"\0" * (pad(len(b)) - len(b))

def msg(obj, opcode, payload=b""):
    size = 8 + len(payload)
    return struct.pack("<II", obj, (size << 16) | opcode) + payload

class Conn:
    def __init__(self):
        rt = os.environ["XDG_RUNTIME_DIR"]
        disp = os.environ.get("WAYLAND_DISPLAY", "wayland-0")
        path = disp if disp.startswith("/") else os.path.join(rt, disp)
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(path)
        self.buf = b""
        self.fds = []

    def send(self, data):
        self.s.sendall(data)

    def recv_more(self):
        fds = array.array("i")
        data, anc, _flags, _addr = self.s.recvmsg(65536, socket.CMSG_LEN(64 * fds.itemsize))
        for level, ctype, cdata in anc:
            if level == socket.SOL_SOCKET and ctype == socket.SCM_RIGHTS:
                fds.frombytes(cdata[: len(cdata) - (len(cdata) % fds.itemsize)])
        for fd in fds:
            os.close(fd)  # we never map the format table; close every received fd
        if not data:
            raise EOFError("compositor closed the connection")
        self.buf += data

    def events(self):
        while True:
            while len(self.buf) >= 8:
                obj, word = struct.unpack_from("<II", self.buf, 0)
                size, opcode = word >> 16, word & 0xFFFF
                if len(self.buf) < size:
                    break
                body = self.buf[8:size]
                self.buf = self.buf[size:]
                yield obj, opcode, body
            self.recv_more()

def dec_str(body, off):
    (n,) = struct.unpack_from("<I", body, off)
    s = body[off + 4: off + 4 + n - 1].decode(errors="replace") if n else ""
    return s, off + 4 + pad(n)

def dec_array(body, off):
    (n,) = struct.unpack_from("<I", body, off)
    return body[off + 4: off + 4 + n], off + 4 + pad(n)

def devname(raw):
    if len(raw) < 8:
        return repr(raw)
    (dev,) = struct.unpack_from("<Q", raw, 0)
    major, minor = os.major(dev), os.minor(dev)
    name = "?"
    for d in ("/dev/dri",):
        for e in sorted(os.listdir(d)):
            p = os.path.join(d, e)
            try:
                st = os.stat(p)
            except OSError:
                continue
            if st.st_rdev == dev:
                name = p
    return f"{major}:{minor} ({name})"

def main():
    c = Conn()
    REG, SYNC1 = 2, 3
    c.send(msg(1, 1, enc_uint(REG)) + msg(1, 0, enc_uint(SYNC1)))
    globals_ = {}
    for obj, op, body in c.events():
        if obj == REG and op == 0:
            name = struct.unpack_from("<I", body, 0)[0]
            iface, off = dec_str(body, 4)
            ver = struct.unpack_from("<I", body, off)[0]
            globals_.setdefault(iface, []).append((name, ver))
        elif obj == 1 and op == 0:
            print("wl_display.error", body, file=sys.stderr)
            return 1
        elif obj == SYNC1 and op == 0:
            break
    print(f"# {sum(len(v) for v in globals_.values())} globals, {len(globals_)} interfaces")
    for iface in sorted(globals_):
        vers = sorted({v for _, v in globals_[iface]})
        print(f"{iface:50s} v{','.join(map(str, vers))}  x{len(globals_[iface])}")

    next_id = 4
    pending = {}
    reqs = b""
    if "zwp_linux_dmabuf_v1" in globals_:
        name, ver = globals_["zwp_linux_dmabuf_v1"][0]
        if ver >= 4:
            dm, fb = next_id, next_id + 1
            next_id += 2
            reqs += msg(REG, 0, enc_uint(name) + enc_str("zwp_linux_dmabuf_v1") + enc_uint(4) + enc_uint(dm))
            reqs += msg(dm, 2, enc_uint(fb))
            pending["feedback"] = fb
    if "wp_presentation" in globals_:
        name, ver = globals_["wp_presentation"][0]
        pr = next_id
        next_id += 1
        reqs += msg(REG, 0, enc_uint(name) + enc_str("wp_presentation") + enc_uint(1) + enc_uint(pr))
        pending["presentation"] = pr
    sync2 = next_id
    reqs += msg(1, 0, enc_uint(sync2))
    c.send(reqs)
    tranche = 0
    for obj, op, body in c.events():
        if obj == pending.get("feedback"):
            if op == 2:
                raw, _ = dec_array(body, 0)
                print("dmabuf default feedback main_device:", devname(raw))
            elif op == 4:
                raw, _ = dec_array(body, 0)
                print(f"  tranche {tranche} target_device:", devname(raw))
            elif op == 5:
                raw, _ = dec_array(body, 0)
                print(f"  tranche {tranche} formats: {len(raw) // 2} format-table indices")
            elif op == 6:
                print(f"  tranche {tranche} flags:", struct.unpack_from('<I', body, 0)[0])
            elif op == 3:
                tranche += 1
            elif op == 1:
                print("  format_table size:", struct.unpack_from('<I', body, 0)[0], "bytes")
        elif obj == pending.get("presentation") and op == 0:
            clk = struct.unpack_from("<I", body, 0)[0]
            names = {0: "CLOCK_REALTIME", 1: "CLOCK_MONOTONIC", 4: "CLOCK_MONOTONIC_RAW", 7: "CLOCK_BOOTTIME"}
            print("wp_presentation clock_id:", clk, names.get(clk, "?"))
        elif obj == 1 and op == 0:
            print("wl_display.error", body, file=sys.stderr)
            return 1
        elif obj == sync2 and op == 0:
            break
    c.s.close()
    return 0

if __name__ == "__main__":
    sys.exit(main())
