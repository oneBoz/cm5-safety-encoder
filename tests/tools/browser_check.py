#!/usr/bin/env python3
"""Browser check of the operator console (add-operator-console 4.1-4.4).

Starts the fake board (with a serial-style log) and tools/se_bridge.py, opens
the console in headless Google Chrome over the DevTools protocol (stdlib
websocket client), and drives it through the spec scenarios. Prints one line
per check and saves screenshots to OUTDIR.

    python3 tests/tools/browser_check.py OUTDIR

Needs Google Chrome and `make -C tests fake-board`. Exit status 1 on any FAIL.
"""
import base64
import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
FAKE = REPO / "tests" / "build" / "fake_board"
BOARD_PORT, HTTP_PORT, DEVTOOLS_PORT = 15501, 18781, 9341

results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""), flush=True)


class Cdp:
    """Minimal Chrome DevTools client over a websocket (text frames only)."""

    def __init__(self, ws_url):
        host, path = ws_url[len("ws://"):].split("/", 1)
        h, p = host.split(":")
        self.s = socket.create_connection((h, int(p)))
        key = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall((f"GET /{path} HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            buf += self.s.recv(4096)
        self.buf = buf.split(b"\r\n\r\n", 1)[1]
        self.id = 0

    def _send(self, obj):
        data = json.dumps(obj).encode()
        mask = os.urandom(4)
        n = len(data)
        hdr = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n)
                               if n < 65536 else bytes([0x80 | 127]) + struct.pack(">Q", n))
        self.s.sendall(hdr + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def _need(self, k):
        while len(self.buf) < k:
            self.buf += self.s.recv(1 << 16)

    def _frame(self):
        self._need(2)
        n, off = self.buf[1] & 0x7F, 2
        if n == 126:
            self._need(4)
            n, off = struct.unpack(">H", self.buf[2:4])[0], 4
        elif n == 127:
            self._need(10)
            n, off = struct.unpack(">Q", self.buf[2:10])[0], 10
        self._need(off + n)
        payload, self.buf = self.buf[off:off + n], self.buf[off + n:]
        return payload

    def call(self, method, **params):
        self.id += 1
        self._send({"id": self.id, "method": method, "params": params})
        while True:
            m = json.loads(self._frame())
            if m.get("id") == self.id:
                if "error" in m:
                    raise RuntimeError(f"{method}: {m['error']}")
                return m.get("result", {})

    def js(self, expr):
        r = self.call("Runtime.evaluate", expression=expr, awaitPromise=True, returnByValue=True)
        if "exceptionDetails" in r:
            raise RuntimeError(f"JS error in {expr!r}: {r['exceptionDetails']}")
        return r.get("result", {}).get("value")

    def text(self, id_):
        return self.js(f"document.getElementById({json.dumps(id_)}).textContent")

    def shot(self, path):
        r = self.call("Page.captureScreenshot", format="png", captureBeyondViewport=True)
        Path(path).write_bytes(base64.b64decode(r["data"]))

    def wait_for(self, expr, timeout):
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            if self.js(expr):
                return time.monotonic() - t0
            time.sleep(0.05)
        return None


def main(outdir):
    outdir = Path(outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    tmp = tempfile.TemporaryDirectory()
    key = os.path.join(tmp.name, "key.bin")
    Path(key).write_bytes(os.urandom(32))
    log = os.path.join(tmp.name, "serial.log")
    board = subprocess.Popen([str(FAKE), "--port", str(BOARD_PORT), "--key", key, "--mode", "running",
                              "--limits", "10000", "200000", "--pos", "150000", "--distance", "0.03", "--log", log],
                             stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, text=True)
    bridge = subprocess.Popen([sys.executable, str(REPO / "tools" / "se_bridge.py"), "--port", str(HTTP_PORT),
                               "--board-host", "127.0.0.1", "--board-port", str(BOARD_PORT), "--key", key,
                               "--log", log], stdout=subprocess.PIPE, text=True)
    url = bridge.stdout.readline().split("open ", 1)[1].strip()
    chrome = subprocess.Popen([CHROME, "--headless=new", f"--remote-debugging-port={DEVTOOLS_PORT}",
                               f"--user-data-dir={tmp.name}/chrome", "--no-first-run", "--window-size=1280,1000",
                               "about:blank"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def board_cmd(cmd):
        board.stdin.write(cmd + "\n")
        board.stdin.flush()

    try:
        tabs = None
        for _ in range(50):
            try:
                tabs = json.load(urllib.request.urlopen(f"http://127.0.0.1:{DEVTOOLS_PORT}/json"))
                break
            except OSError:
                time.sleep(0.2)
        c = Cdp([t for t in tabs if t["type"] == "page"][0]["webSocketDebuggerUrl"])
        c.call("Page.enable")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
        c.call("Page.navigate", url=url)
        time.sleep(2.5)

        # ---------------------------------------------------------- 4.1 sections
        check("banner running", c.text("stitle") == "Running", c.text("stitle"))
        check("header shows board, build, boot id",
              all(s in c.text("meta") for s in ("127.0.0.1", "FAKEBRD1", "FA4EB007")), c.text("meta"))
        check("position 150 000", c.text("pos") == "150 000", c.text("pos"))
        check("limits from status v3", c.text("lmin") == "Min 10 000" and c.text("lmax") == "Max 200 000",
              c.text("lmin") + " / " + c.text("lmax"))
        mark = c.js("""(function(){var g=document.getElementById('gauge').getBoundingClientRect(),
                        m=document.getElementById('gmark').getBoundingClientRect(),
                        w=document.getElementById('gwin').getBoundingClientRect();
                        return {mark:(m.left+m.width/2-g.left)/g.width, wl:(w.left-g.left)/g.width, wr:(w.right-g.left)/g.width,
                                hidden:document.getElementById('gmark').hidden};})()""")
        lo, hi = 10000 - 190000 * 0.06, 200000 + 190000 * 0.06
        want = (150000 - lo) / (hi - lo)
        check("gauge marker at the reported position", not mark["hidden"] and abs(mark["mark"] - want) < 0.01,
              f"marker {mark['mark']:.3f}, expected {want:.3f}")
        check("marker inside the window", mark["wl"] < mark["mark"] < mark["wr"])
        check("yaw / distance / tolerance shown",
              c.text("dist") == "0.0300" and c.text("tol") == "0.1000" and c.text("margin") == "+0.0700",
              f"{c.text('dist')} {c.text('tol')} {c.text('margin')}")
        check("bounds from status v3", c.text("bounds") == "0.010 to 0.500 rad (build-time)", c.text("bounds"))
        check("events listed", "Acknowledged: running" in c.text("events") and "Trip: power-up" in c.text("events"),
              c.text("events")[:80])
        check("diagnostics cycle figures from the log", "µs" in c.text("cycle"), c.text("cycle"))
        check("no acknowledge control",
              c.js("![...document.querySelectorAll('button')].some(b=>/ack|reset|acknowledge/i.test(b.textContent))"))
        c.shot(outdir / "console-running-light.png")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "dark"}])
        time.sleep(0.4)
        bg = c.js("getComputedStyle(document.body).backgroundColor")
        check("dark appearance follows the system", bg == "rgb(0, 0, 0)", bg)
        c.shot(outdir / "console-running-dark.png")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
        res = c.js("JSON.stringify(performance.getEntriesByType('resource').map(e=>e.name))")
        foreign = [u for u in json.loads(res) if not u.startswith("http://127.0.0.1:")]
        check("only 127.0.0.1 resources", not foreign, str(foreign[:3]))

        # ---------------------------------------------------------- 4.3 tolerance flow
        def apply(v):
            c.js(f"document.getElementById('tolin').value='{v}'")
            c.js("document.getElementById('apply').click()")

        def result_after(v):
            c.js("document.getElementById('result').textContent=''")
            apply(v)
            c.wait_for("!/Sending/.test(document.getElementById('result').textContent) && "
                       "document.getElementById('result').textContent.length>0", 3)
            return c.text("result")

        r = result_after("0.04")
        check("0.04 while running -> applied", r.startswith("applied: requested 0.040"), r)
        r = result_after("0.08")
        check("0.08 while running -> running", r.startswith("running:"), r)
        logtext = lambda: Path(log).read_text(errors="replace")
        r = result_after("0.6")
        check("0.6 -> not sent, bounds explained", r.startswith("Not sent") and "0.010 to 0.500" in r, r)
        time.sleep(0.3)
        check("0.6 never reached the board", "0.600000" not in logtext())
        apply("0.02")
        opened = c.wait_for("document.getElementById('confirm').open", 2)
        check("0.02 below the distance -> confirmation alert", opened is not None)
        check("alert states the distance", "0.030 rad" in c.text("al-m"), c.text("al-m"))
        check("Cancel is focused (default)", c.js("document.activeElement && document.activeElement.id") == "al-cancel")
        c.shot(outdir / "console-confirm-alert.png")
        c.call("Input.dispatchKeyEvent", type="keyDown", key="Escape", code="Escape", windowsVirtualKeyCode=27)
        c.call("Input.dispatchKeyEvent", type="keyUp", key="Escape", code="Escape", windowsVirtualKeyCode=27)
        c.wait_for("!document.getElementById('confirm').open", 2)
        time.sleep(0.4)
        check("Esc cancels the alert", c.text("result").startswith("Cancelled"), c.text("result"))
        check("cancel sent nothing", "0.020000" not in logtext())
        apply("0.02")
        c.wait_for("document.getElementById('confirm').open", 2)
        c.js("document.getElementById('al-ok').click()")
        dt = c.wait_for("document.getElementById('stitle').textContent==='Tripped: discrepancy'", 3)
        check("confirm -> applied, then Tripped: discrepancy", dt is not None, f"{dt}")
        dt = c.wait_for("/Trip: discrepancy/.test(document.getElementById('events').textContent)", 2.5)
        check("trip event listed within the poll", dt is not None, f"{dt}")
        check("ack instruction shown while tripped", c.js("!document.getElementById('ackhint').hidden"))
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "dark"}])
        time.sleep(1.0)
        c.shot(outdir / "console-tripped-dark.png")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])

        # ---------------------------------------------------------- 4.2 not responding
        board_cmd("stop")
        t0 = time.monotonic()
        dt = c.wait_for("document.getElementById('stitle').textContent==='Board not responding'", 4)
        check("board stopped -> 'Board not responding' within 2 s", dt is not None and dt <= 2.3,
              f"{dt:.2f} s" if dt else "never")
        check("values blanked", all(c.text(i) == "—" for i in ("pos", "yaw", "dist", "tol", "margin")),
              " ".join(c.text(i) for i in ("pos", "yaw", "dist", "tol", "margin")))
        check("Apply disabled", c.js("document.getElementById('apply').disabled"))
        c.shot(outdir / "console-offline-light.png")
        board_cmd("start")
        dt = c.wait_for("document.getElementById('stitle').textContent!=='Board not responding'", 3)
        check("recovers after start", dt is not None, c.text("stitle"))

        # ---------------------------------------------------------- 4.4 accessibility
        small = c.js("""[...document.querySelectorAll('button,input')].filter(e=>e.offsetParent!==null)
                        .map(e=>{var r=e.getBoundingClientRect();return [e.id||e.textContent.trim(),r.width,r.height]})
                        .filter(x=>x[1]<44||x[2]<44)""")
        check("every visible control >= 44 x 44 px", not small, str(small))
        order = c.js("""(function(){var seen=[];document.body.focus();
                         var f=[...document.querySelectorAll('button,input,a[href]')].filter(e=>!e.disabled&&e.offsetParent!==null);
                         return f.map(e=>e.id||e.textContent.trim());})()""")
        check("controls reachable by keyboard", {"minus", "tolin", "plus", "apply"} <= set(order), str(order))
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
        c.js("document.documentElement.style.filter='grayscale(1)'")
        time.sleep(0.3)
        c.shot(outdir / "console-tripped-greyscale.png")
        c.js("document.documentElement.style.filter=''")
    finally:
        chrome.terminate()
        bridge.terminate()
        try:
            board_cmd("quit")
        except OSError:
            pass
        board.wait(timeout=5)
        tmp.cleanup()
    print(f"{sum(results)}/{len(results)} checks passed; screenshots in {outdir}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "tests/build/browser"))
