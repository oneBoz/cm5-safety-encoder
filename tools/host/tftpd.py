#!/usr/bin/env python3
"""Minimal read-only TFTP server (RFC 1350 + blksize/tsize/timeout options).

Serves files from a single directory to the CM5 bootloader. Runs without root
on macOS (Mojave+ allows binding port 69 as a normal user).

Usage: python3 tools/host/tftpd.py [--root DIR] [--bind 0.0.0.0] [--port 69]

flash.py uses OneFileServer: the same server, serving exactly one file under
one name, only while a flash runs.
"""
import argparse
import os
import socket
import struct
import threading
import time

RRQ, WRQ, DATA, ACK, ERROR, OACK = 1, 2, 3, 4, 5, 6
ERR_NOT_FOUND, ERR_ACCESS, ERR_ILLEGAL = 1, 2, 4


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def send_error(sock, addr, code, msg):
    sock.sendto(struct.pack("!HH", ERROR, code) + msg.encode() + b"\0", addr)


def parse_request(pkt):
    parts = pkt[2:].split(b"\0")
    filename, mode = parts[0].decode(errors="replace"), parts[1].decode().lower()
    opts = {}
    for i in range(2, len(parts) - 1, 2):
        if parts[i]:
            opts[parts[i].decode().lower()] = parts[i + 1].decode()
    return filename, mode, opts


def serve_file(root, bind_ip, client, filename, opts, only=None):
    path = os.path.realpath(os.path.join(root, filename.lstrip("/")))
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((bind_ip, 0))
    try:
        if only is not None and filename.lstrip("/") != only:
            log(f"{client[0]} RRQ {filename}: refused, only {only} is served")
            send_error(sock, client, ERR_NOT_FOUND, "file not found")
            return
        if not path.startswith(os.path.realpath(root) + os.sep):
            send_error(sock, client, ERR_ACCESS, "access violation")
            return
        if not os.path.isfile(path):
            log(f"{client[0]} RRQ {filename}: not found")
            send_error(sock, client, ERR_NOT_FOUND, "file not found")
            return

        size = os.path.getsize(path)
        blksize, timeout = 512, 1.0
        oack = {}
        if "blksize" in opts:
            blksize = max(8, min(65464, int(opts["blksize"])))
            oack["blksize"] = str(blksize)
        if "timeout" in opts:
            timeout = max(1, min(255, int(opts["timeout"])))
            oack["timeout"] = str(timeout)
        if "tsize" in opts:
            oack["tsize"] = str(size)
        sock.settimeout(timeout)

        def exchange(pkt, expect_block):
            for _ in range(6):
                sock.sendto(pkt, client)
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    try:
                        data, addr = sock.recvfrom(1024)
                    except socket.timeout:
                        break
                    if addr != client or len(data) < 4:
                        continue
                    op, blk = struct.unpack("!HH", data[:4])
                    if op == ERROR:
                        raise ConnectionAbortedError(data[4:].rstrip(b"\0").decode(errors="replace"))
                    if op == ACK and blk == expect_block:
                        return
            raise TimeoutError(f"no ACK for block {expect_block}")

        log(f"{client[0]} RRQ {filename} ({size} bytes, blksize {blksize})")
        start = time.monotonic()
        if oack:
            body = b"".join(k.encode() + b"\0" + v.encode() + b"\0" for k, v in oack.items())
            exchange(struct.pack("!H", OACK) + body, 0)

        block = 0
        with open(path, "rb") as f:
            while True:
                chunk = f.read(blksize)
                block += 1
                exchange(struct.pack("!HH", DATA, block & 0xFFFF) + chunk, block & 0xFFFF)
                if len(chunk) < blksize:
                    break
        dt = time.monotonic() - start
        log(f"{client[0]} sent {filename} in {dt:.2f}s ({size / max(dt, 1e-6) / 1e6:.2f} MB/s)")
    except (TimeoutError, ConnectionAbortedError) as e:
        log(f"{client[0]} {filename}: aborted: {e}")
    finally:
        sock.close()


def serve_loop(sock, root, bind_ip, only=None, stop=None):
    """Answer requests on sock until stop (a threading.Event) is set."""
    sock.settimeout(0.2)
    while stop is None or not stop.is_set():
        try:
            pkt, client = sock.recvfrom(2048)
        except socket.timeout:
            continue
        except OSError:
            return
        if len(pkt) < 4:
            continue
        op = struct.unpack("!H", pkt[:2])[0]
        if op == RRQ:
            try:
                filename, _mode, opts = parse_request(pkt)
            except (IndexError, UnicodeDecodeError, ValueError):
                send_error(sock, client, ERR_ILLEGAL, "bad request")
                continue
            threading.Thread(target=serve_file, args=(root, bind_ip, client, filename, opts, only),
                             daemon=True).start()
        elif op == WRQ:
            send_error(sock, client, ERR_ACCESS, "read-only server")


class OneFileServer:
    """Serve one file, under one name, until stop(). Any other name is refused."""

    def __init__(self, root, name, bind="0.0.0.0", port=69):
        self.root, self.name, self.bind = os.path.realpath(root), name, bind
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind((bind, port))     # raises if the port is taken (another tftpd running)
        self.port = self.sock.getsockname()[1]
        self._stop = threading.Event()
        self._thread = threading.Thread(target=serve_loop,
                                        args=(self.sock, self.root, bind, name, self._stop),
                                        daemon=True)

    def start(self):
        self._thread.start()
        return self

    def stop(self):
        self._stop.set()
        self._thread.join(2)
        self.sock.close()


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=os.path.join(here, "..", "..", "..", "tftpboot"))  # CM5/tftpboot
    ap.add_argument("--bind", default="0.0.0.0",
                    help="listen address; macOS only allows non-root port 69 on 0.0.0.0")
    ap.add_argument("--port", type=int, default=69)
    args = ap.parse_args()
    root = os.path.realpath(args.root)
    os.makedirs(root, exist_ok=True)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind((args.bind, args.port))
    log(f"TFTP serving {root} on {args.bind}:{args.port}")
    serve_loop(sock, root, args.bind)


if __name__ == "__main__":
    main()
