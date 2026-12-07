"""A fake of the CM5's U-Boot, for host tests of flash.py and emmc_switch.py.

It stands in for the serial port (read/write, like pyserial) and behaves like
the board's U-Boot as read on 2026-12-04 (task 4.1/4.1b):
  - power_cycle() prints a boot banner and the countdown (no newline); one key
    stops it, otherwise `bootcmd` runs;
  - the prompt `U-Boot> `, echo of typed characters, `;` and if/then/else/fi,
    ${var} and $? expansion, single quotes;
  - commands: version help printenv setenv saveenv echo run fatls fatload
    fatwrite mv rm crc32 tftp bootcircle. `mv` replaces an existing target
    silently; `mv` and `rm` of a missing file return 1;
  - tftp is a real TFTP client (UDP) against the station's server;
  - a folder stands in for `mmc 0:1`;
  - bootcircle of an image containing b"@@BUILD:<id>@@" prints the firmware's
    banner and `TRIP power-up`, then the board ignores input like the firmware.

Faults (set in .faults): "no_countdown", "cut_tftp", "corrupt_ram" (one byte
after tftp), "readback_wrong" (file name whose fatload returns a changed byte),
"fatwrite_error" (file name), "power_loss_at" (substring of a command: the
board goes silent there; a fatwrite is left half written).

Everything received is kept in .received (raw bytes) and .lines (command lines).
"""
import os
import re
import shlex
import socket
import struct
import time
import zlib


def _read(path):
    with open(path, "rb") as f:
        return f.read()


def _write(path, data):
    with open(path, "wb") as f:
        f.write(data)


COUNTDOWN = b"\x1b[2KHit any key to stop autoboot: "
PROMPT = b"U-Boot> "
KNOWN = {"version", "help", "printenv", "setenv", "saveenv", "echo", "run", "fatls", "fatload",
         "fatwrite", "mv", "rm", "crc32", "tftp", "bootcircle", "mmc", "ping", "usb"}

BOARD_ENV = {
    "bootcmd": "run circle_boot_tftp",
    "bootdelay": "3",
    "circle_boot": "if run circle_load_tftp; then bootcircle 0x80000;fi",
    "circle_boot_tftp": "if run circle_load_tftp; then bootcircle 0x80000;fi",
    "circle_load": "fatload ${circle_dev} ${circle_part} ${circle_addr} ${circle_kernel}",
    "circle_load_tftp": "tftp 0x80000 k.img",
    "circle_addr": "0x80000",
    "circle_dev": "mmc",
    "circle_part": "0:1",
    "circle_kernel": "kernel_2712.img",
    "ipaddr": "192.168.2.48",
    "serverip": "192.168.2.44",
    "netdev": "eth1",
    "loadaddr": "0x1000000",
    "web_enable": "1",
    "web_file": "test.img",
    "stdin": "serial,usbkbd",
    "filesize": "6eca8",          # saved on the real board by an earlier load
    "fileaddr": "80000",
}


class FakeUBoot:
    def __init__(self, fs_dir, tftp_addr=("127.0.0.1", 9), env=None, countdown_reads=40):
        # tftp_addr defaults to the discard port: nothing answers, so a test never
        # fetches a real k.img from a TFTP server running on this machine.
        self.fs = fs_dir
        self.tftp_addr = tftp_addr
        self.env = dict(BOARD_ENV if env is None else env)
        self.saved_env = dict(self.env)
        self.countdown_reads = countdown_reads
        self.faults = {}
        self.out = bytearray()
        self.inbuf = bytearray()
        self.received = bytearray()
        self.received_before_countdown = bytearray()
        self.lines = []
        self.ram = {}
        self.state = "off"           # off, countdown, prompt, firmware, dead
        self._idle = 0
        self.boots = []              # build IDs started by bootcircle
        self.tftp_requests = []

    # -- serial port interface (pyserial-like) -------------------------------
    def read(self, n=4096):
        if not self.out:
            time.sleep(0.002)
            if self.state == "countdown":
                self._idle += 1
                if self._idle >= self.countdown_reads:
                    self._emit(b"\x1b[2KHit any key to stop autoboot: 0 \r\n")
                    self._autoboot()
            return b""
        data, self.out = bytes(self.out[:n]), self.out[n:]
        return data

    def write(self, data):
        self.received += data
        if self.state in ("off", "dead", "firmware"):
            if self.state == "off":
                self.received_before_countdown += data
            return len(data)
        if self.state == "countdown":
            self.state = "prompt"
            self._emit(b"\x1b[2KHit any key to stop autoboot: 0 \r\n" + PROMPT)
            return len(data)
        for b in data:
            if b == 0x0D:
                line = self.inbuf.decode(errors="replace")
                self.inbuf.clear()
                self._emit(b"\r\n")
                self.lines.append(line)
                self.execute(line)
                if self.state == "prompt":
                    self._emit(PROMPT)
            else:
                self.inbuf.append(b)
                self._emit(bytes([b]))
        return len(data)

    def close(self):
        pass

    # -- board events ---------------------------------------------------------
    def power_cycle(self):
        self.env = dict(self.saved_env)
        self.ram = {}
        self.usb_started = False
        self.inbuf.clear()
        if self.faults.get("no_countdown"):
            self.state = "off"
            return
        self._emit(b"\r\nU-Boot 2026.07-g29ac9eb0e3a9-dirty (fake)\r\n\r\nDRAM:  4 GiB\r\n"
                   b"Loading Environment from FAT... OK\r\n")
        if self.env.get("web_enable") == "1":
            self.usb_started = True       # web_preboot runs "usb start"
            self._emit(b"Web loader: asking 192.168.2.44 for test.img\r\n")
            self.tftp_requests.append(self.env.get("web_file", "test.img"))
            self._emit(b"Web loader: no test.img, continuing boot\r\n")
        self._emit(COUNTDOWN + b"3")
        self.state = "countdown"
        self._idle = 0

    def _autoboot(self):
        self.state = "prompt"
        self.execute(self.env.get("bootcmd", ""))
        if self.state == "prompt":
            self._emit(PROMPT)

    def _emit(self, b):
        if self.state != "dead":
            self.out += b

    def say(self, text):
        self._emit(text.replace("\n", "\r\n").encode())

    # -- the shell ------------------------------------------------------------
    def execute(self, script):
        rc = 0
        for node in self._parse(self._tokens(script))[0]:
            if self.state != "prompt":
                break
            rc = self._exec(node)
        return rc

    @staticmethod
    def _split(script):
        stmts, cur, q = [], "", None
        for c in script:
            if q:
                cur += c
                if c == q:
                    q = None
            elif c in "'\"":
                q = c
                cur += c
            elif c == ";":
                stmts.append(cur)
                cur = ""
            else:
                cur += c
        stmts.append(cur)
        return stmts

    def _tokens(self, script):
        toks = []
        for s in self._split(script):
            s = s.strip()
            while s:
                m = re.match(r"^(if|then|else|fi)(\s+|$)", s)
                if not m:
                    toks.append(s)
                    break
                toks.append(m.group(1))
                s = s[m.end():].strip()
        return toks

    def _parse(self, toks, i=0, stops=()):
        nodes = []
        while i < len(toks):
            t = toks[i]
            if t in stops:
                return nodes, i
            if t == "if":
                cond, i = self._parse(toks, i + 1, ("then",))
                then, i = self._parse(toks, i + 1, ("else", "fi"))
                els = []
                if i < len(toks) and toks[i] == "else":
                    els, i = self._parse(toks, i + 1, ("fi",))
                nodes.append(("if", cond, then, els))
                i += 1
            else:
                nodes.append(("cmd", t))
                i += 1
        return nodes, i

    def _exec(self, node):
        if node[0] == "if":
            rc = 0
            for n in node[1]:
                rc = self._exec(n)
            branch = node[2] if rc == 0 else node[3]
            rc = 0
            for n in branch:
                if self.state != "prompt":
                    break
                rc = self._exec(n)
            return rc
        rc = self._command(node[1])
        self.env["?"] = str(rc)
        return rc

    def _expand(self, text):
        out, q = "", False
        i = 0
        while i < len(text):
            c = text[i]
            if c == "'":
                q = not q
                out += c
                i += 1
                continue
            if c == "$" and not q:
                m = re.match(r"\$\{([^}]+)\}|\$(\?|\w+)", text[i:])
                if m:
                    out += self.env.get(m.group(1) or m.group(2), "")
                    i += m.end()
                    continue
            out += c
            i += 1
        return out

    def _command(self, stmt):
        for k, v in self.faults.items():
            if k == "power_loss_at" and v in stmt:
                self._power_loss(stmt)
                return 1
        if stmt.startswith("setenv "):
            parts = shlex.split(stmt)
            name, value = parts[1], " ".join(parts[2:])
            if value:
                self.env[name] = value
            else:
                self.env.pop(name, None)
            return 0
        try:
            argv = shlex.split(self._expand(stmt))
        except ValueError:
            self.say("syntax error\n")
            return 1
        if not argv:
            return 0
        name, args = argv[0], argv[1:]
        fn = getattr(self, "c_" + name, None)
        if name not in KNOWN or fn is None:
            self.say(f"Unknown command '{name}' - try 'help'\n")
            return 1
        return fn(args)

    def _power_loss(self, stmt):
        if stmt.startswith("fatwrite"):
            argv = shlex.split(self._expand(stmt))
            data = self._ram_read(int(argv[3], 16), int(argv[5], 16))
            with open(self._path(argv[4]), "wb") as f:
                f.write(data[:len(data) // 2])
        self.state = "dead"

    # -- files and RAM ----------------------------------------------------------
    def _path(self, name):
        name = name.lstrip("/")
        assert "/" not in name and name not in ("", ".", "..")
        return os.path.join(self.fs, name)

    def _ram_read(self, addr, size):
        data = self.ram.get(addr, b"")
        return (data + bytes(max(0, size - len(data))))[:size]

    # -- commands ---------------------------------------------------------------
    def c_version(self, a):
        self.say("U-Boot 2026.07-g29ac9eb0e3a9-dirty (fake)\n")
        return 0

    def c_help(self, a):
        if a and a[0] not in KNOWN:
            self.say(f"Unknown command '{a[0]}' - try 'help' without arguments for list of all known commands\n\n")
            return 1
        self.say(f"{a[0] if a else 'help'} - fake help\n\nUsage:\n{a[0] if a else 'help'} ...\n")
        return 0

    def c_printenv(self, a):
        keys = a or sorted(k for k in self.env if k != "?")
        for k in keys:
            if k in self.env:
                self.say(f"{k}={self.env[k]}\n")
            else:
                self.say(f"## Error: \"{k}\" not defined\n")
                return 1
        if not a:
            self.say("\nEnvironment size: 3530/16380 bytes\n")
        return 0

    def c_saveenv(self, a):
        self.say("Saving Environment to FAT... OK\n")
        self.saved_env = {k: v for k, v in self.env.items() if k != "?"}
        return 0

    def c_echo(self, a):
        self.say(" ".join(a) + "\n")
        return 0

    def c_run(self, a):
        rc = 0
        for var in a:
            rc = self.execute(self.env.get(var, ""))
        return rc

    def c_fatls(self, a):
        n = 0
        for name in sorted(os.listdir(self.fs)):
            p = os.path.join(self.fs, name)
            if os.path.isdir(p):
                self.say(f"            {name}/\n")
            else:
                self.say(f"{os.path.getsize(p):9d}   {name}\n")
                n += 1
        self.say(f"\n{n} file(s), 0 dir(s)\n\n")
        return 0

    def c_fatload(self, a):
        addr, name = int(a[2], 16), a[3]
        p = self._path(name)
        if not os.path.isfile(p):
            self.say(f"Failed to load '{name}'\n")
            return 1
        data = bytearray(_read(p))
        if self.faults.get("readback_wrong") == name and data:
            data[len(data) // 2] ^= 0xFF
        self.ram[addr] = bytes(data)
        self.env["filesize"] = f"{len(data):x}"
        self.env["fileaddr"] = f"{addr:x}"
        self.say(f"{len(data)} bytes read in 3 ms (1 MiB/s)\n")
        return 0

    def c_fatwrite(self, a):
        addr, name, size = int(a[2], 16), a[3], int(a[4], 16)
        if self.faults.get("fatwrite_error") == name:
            self.say("Error: writing contents\n** Unable to write file **\n")
            return 1
        with open(self._path(name), "wb") as f:
            f.write(self._ram_read(addr, size))
        self.say(f"{size} bytes written in 7 ms (1 MiB/s)\n")
        return 0

    def c_mv(self, a):
        src, dst = self._path(a[2]), self._path(a[3])
        if not os.path.isfile(src):
            return 1
        os.replace(src, dst)
        return 0

    def c_rm(self, a):
        p = self._path(a[2])
        if not os.path.isfile(p):
            self.say(f"{a[2]}: doesn't exist (-2)\n")
            return 1
        os.remove(p)
        return 0

    def c_crc32(self, a):
        addr, size = int(a[0], 16), int(a[1], 16)
        crc = zlib.crc32(self._ram_read(addr, size)) & 0xFFFFFFFF
        self.say(f"CRC32 for {addr:08x} ... {addr + size - 1:08x} ==> {crc:08x}\n")
        return 0

    def c_usb(self, a):
        if a != ["start"]:
            self.say("usb - USB sub-system\n")
            return 1
        if self.usb_started:
            self.say("USB is already started.\n")
        else:
            self.usb_started = True
            self.say("starting USB...\nBus usb@200000: 1 USB Device(s) found\n")
        return 0

    def c_tftp(self, a):
        addr, name = int(a[0], 16), a[1]
        if not self.usb_started:          # only the onboard eth0, no cable: fails at once
            return 1
        if self.faults.get("arp_first") and not getattr(self, "_arp_missed", False):
            self._arp_missed = True       # a freshly started adapter misses the first ARP
            self.say("Loading: *\nARP Retry count exceeded; starting again\n")
            return 1
        self.tftp_requests.append(name)
        self.say(f"Using r8152_eth device\nTFTP from server 192.168.2.44; our IP address is 192.168.2.48\n"
                 f"Filename '{name}'.\nLoad address: {addr:#x}\nLoading: *")
        data = self._tftp_get(name)
        if data is None:
            self.say("T T T \nRetry count exceeded; starting again\n")
            return 1
        if self.faults.get("corrupt_ram") and data:
            data = bytearray(data)
            data[len(data) // 3] ^= 0x01
            data = bytes(data)
        self.ram[addr] = data
        self.env["filesize"] = f"{len(data):x}"
        self.env["fileaddr"] = f"{addr:x}"
        self.say(f"#####\ndone\nBytes transferred = {len(data)} ({len(data):x} hex)\n")
        return 0

    def _tftp_get(self, name):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.settimeout(1.0)
        try:
            s.sendto(struct.pack("!H", 1) + name.encode() + b"\0octet\0blksize\0" + b"1468\0", self.tftp_addr)
            data, blk, blksize = bytearray(), 0, 512
            while True:
                pkt, srv = s.recvfrom(70000)
                op = struct.unpack("!H", pkt[:2])[0]
                if op == 5:                  # ERROR
                    return None
                if op == 6:                  # OACK
                    opts = pkt[2:].split(b"\0")
                    if b"blksize" in opts:
                        blksize = int(opts[opts.index(b"blksize") + 1])
                    s.sendto(struct.pack("!HH", 4, 0), srv)
                    continue
                if op == 3:
                    n = struct.unpack("!H", pkt[2:4])[0]
                    if n == (blk + 1) & 0xFFFF:
                        blk += 1
                        data += pkt[4:]
                        if self.faults.get("cut_tftp") and blk >= 2:
                            return None      # stop acknowledging: the transfer dies
                    s.sendto(struct.pack("!HH", 4, n), srv)
                    if len(pkt) - 4 < blksize:
                        return bytes(data)
        except (socket.timeout, OSError):
            return None
        finally:
            s.close()

    def c_bootcircle(self, a):
        addr = int(a[0], 16)
        m = re.search(rb"@@BUILD:([\w.\-]+)@@", self.ram.get(addr, b""))
        self.say("## Starting Circle application at 0x80000 ...\n")
        self.state = "firmware"
        if m:
            bid = m.group(1).decode()
            self.boots.append(bid)
            self.say(f"00:00:00.13 kernel: safety-encoder {bid}, built Dec  4 2026 01:00:00\n"
                     f"00:00:00.99 safety: [    0.000000] TRIP power-up pos=untrusted\n")
        return 0


def image(build_id, size=300000):
    """A stand-in firmware image carrying its build ID."""
    marker = f"@@BUILD:{build_id}@@".encode()
    body = bytes((i * 7 + len(build_id)) & 0xFF for i in range(size - len(marker)))
    return body[:1000] + marker + body[1000:]
