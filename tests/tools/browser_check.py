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


def start_pair(tmpdir, key, board_port, http_port, board_args, name):
    """A fake board with a serial-style log plus a bridge; returns (board, bridge, url, log)."""
    log = os.path.join(tmpdir, name + ".log")
    board = subprocess.Popen([str(FAKE), "--port", str(board_port), "--key", key, "--mode", "running",
                              "--log", log] + board_args, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, text=True)
    bridge = subprocess.Popen([sys.executable, str(REPO / "tools" / "se_bridge.py"), "--port", str(http_port),
                               "--board-host", "127.0.0.1", "--board-port", str(board_port), "--key", key,
                               "--log", log], stdout=subprocess.PIPE, text=True)
    url = bridge.stdout.readline().split("open ", 1)[1].strip()
    return board, bridge, url, log


def stop_pair(board, bridge):
    bridge.terminate()
    bridge.wait(timeout=5)
    try:
        board.stdin.write("quit\n")
        board.stdin.flush()
    except OSError:
        pass
    board.wait(timeout=5)


def visible(c, id_):
    return c.js(f"(function(){{var e=document.getElementById({json.dumps(id_)});"
                f"return !!e && e.offsetParent!==null && !e.closest('[hidden]');}})()")


def manual_el_checks(c, outdir, tmpdir, key):
    """add-manual-elevation-test-input 5.2: the test elevation control on a
    manual build (fake_board --zone 0 0 --el-source manual)."""
    board, bridge, url, log = start_pair(tmpdir, key, BOARD_PORT + 1, HTTP_PORT + 1,
                                         ["--zone", "0", "0", "--el-source", "manual"], "manual")
    logtext = lambda: Path(log).read_text(errors="replace")
    try:
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
        c.call("Page.navigate", url=url)
        c.wait_for("!document.getElementById('ztest').hidden && document.getElementById('elin').max!==''", 5)
        check("manual: badge shown", visible(c, "ztest") and c.text("ztest").strip().startswith("TEST: manual elevation"),
              c.text("ztest")[:40])
        check("manual: field and Set shown", visible(c, "elin") and visible(c, "elset"))
        b = c.js("[document.getElementById('elin').min, document.getElementById('elin').max, document.getElementById('elin').step]")
        check("manual: field bounded to the travel 0..90, step 0.1", b == ["0", "90", "0.1"], str(b))
        check("manual: starts at +45.0°", c.text("zel") == "+45.0°", c.text("zel"))

        def set_field(v):
            c.js("document.getElementById('elres').textContent=''")
            c.js(f"document.getElementById('elin').value='{v}'")
            c.js("document.getElementById('elset').click()")
            return c.wait_for("!/Sending/.test(document.getElementById('elres').textContent) && "
                              "document.getElementById('elres').textContent.length>0", 3)

        # spec "Set from the field"
        n0 = logtext().count("TESTEL")
        dt = set_field("30.0")
        r = c.text("elres")
        check("manual: 30.0 -> applied within 1 s", dt is not None and dt <= 1.0 and r.startswith("applied: target 30.000"),
              f"{dt and round(dt, 2)} s: {r}")
        time.sleep(0.3)
        check("manual: one request sent", logtext().count("TESTEL") - n0 == 1, str(logtext().count("TESTEL") - n0))
        mid = c.text("zel")
        dt = c.wait_for("document.getElementById('zel').textContent==='+30.0°'", 2)
        check("manual: cursor moves to +30.0° (about 0.5 s at 30°/s)", dt is not None, f"mid {mid}, then {c.text('zel')}")
        cy = c.js("+document.getElementById('zcur').getAttribute('cy')")
        ty = c.js("+document.getElementById('ztgt').getAttribute('y1')")
        check("manual: target line shown at the cursor's elevation",
              c.js("document.getElementById('ztgt').getAttribute('visibility')") == "visible" and abs(cy - ty) < 1.0,
              f"cursor y {cy}, line y {ty}")
        c.shot(outdir / "console-manual-el-light.png")

        # spec "Board rejects the target": the field's bounds stop it first
        n0 = logtext().count("TESTEL")
        c.js("document.getElementById('elin').value='95'")
        c.js("document.getElementById('elset').click()")
        time.sleep(0.4)
        r = c.text("elres")
        check("manual: 95 -> not sent, travel explained", r.startswith("Not sent") and "0.0° to 90.0°" in r, r)
        check("manual: 95 never reached the board", logtext().count("TESTEL") == n0)
        # ... and if sent anyway (bounds removed), the board refuses and the cursor stays
        c.js("document.getElementById('elin').removeAttribute('max')")
        set_field("95")
        r = c.text("elres")
        check("manual: 95 sent directly -> out-of-bounds shown", r.startswith("out-of-bounds") and "stays 30.000" in r, r)
        time.sleep(0.5)
        check("manual: cursor does not move", c.text("zel") == "+30.0°", c.text("zel"))

        # click a row: its centre (row 60 -> 60.5°)
        pt = c.js("""(function(){var f=document.querySelector('#zmap .zframe');f.scrollIntoView({block:'center'});
                     var r=f.getBoundingClientRect();return [r.left+r.width*0.5, r.bottom-(60.5/90)*r.height];})()""")
        time.sleep(0.2)
        c.js("document.getElementById('elres').textContent=''")
        for t in ("mouseMoved", "mousePressed", "mouseReleased"):
            c.call("Input.dispatchMouseEvent", type=t, x=pt[0], y=pt[1], button="left", clickCount=1)
        c.wait_for("/^applied/.test(document.getElementById('elres').textContent)", 2)
        check("manual: click a row -> its centre is set", c.text("elres").startswith("applied: target 60.500")
              and c.js("document.getElementById('elin').value") == "60.5", c.text("elres"))
        dt = c.wait_for("document.getElementById('zel').textContent==='+60.5°'", 3)
        check("manual: cursor follows to +60.5°", dt is not None, c.text("zel"))

        dt = c.wait_for("/Test elevation set to 60.5°/.test(document.getElementById('events').textContent)", 2.5)
        ev = c.text("events")
        check("manual: events list the sets and the test build",
              dt is not None and "Test elevation set to 30°" in ev and "Test elevation 95° refused: out-of-bounds" in ev
              and "Test build: elevation is manual" in ev, ev[:120])
        small = c.js("""['elin','elset'].map(i=>{var r=document.getElementById(i).getBoundingClientRect();return [i,r.width,r.height]})
                        .filter(x=>x[1]<44||x[2]<44)""")
        check("manual: field and Set >= 44 x 44 px", not small, str(small))
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "dark"}])
        time.sleep(0.4)
        c.js("window.scrollTo(0,0)")
        c.shot(outdir / "console-manual-el-dark.png")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
    finally:
        stop_pair(board, bridge)


def drag_handle_checks(c, outdir, tmpdir, key):
    """add-elevation-drag-handle 2.1-2.3: the drag handle on a manual build
    (keyboard, drag, send limit, Esc, no reply, size)."""
    board, bridge, url, log = start_pair(tmpdir, key, BOARD_PORT + 3, HTTP_PORT + 3,
                                         ["--zone", "0", "0", "--el-source", "manual"], "drag")
    sets = lambda: Path(log).read_text(errors="replace").count("TESTEL")
    res = lambda: c.text("elres")

    def board_cmd(cmd):
        board.stdin.write(cmd + "\n")
        board.stdin.flush()

    def key(k, code):
        for t in ("rawKeyDown", "keyUp"):
            c.call("Input.dispatchKeyEvent", type=t, key=k, code=k, windowsVirtualKeyCode=code)

    def mouse(t, x, y):
        c.call("Input.dispatchMouseEvent", type=t, x=x, y=y, button="left", buttons=1 if t != "mouseReleased" else 0,
               clickCount=1)

    def handle_xy():   # screen centre of the pill
        return c.js("(function(){var r=document.querySelector('#zh .zhpill').getBoundingClientRect();"
                    "return [r.left+r.width/2, r.top+r.height/2];})()")

    def y_of(deg):     # screen y of an elevation on the map
        return c.js(f"(function(){{var r=document.querySelector('#zmap .zframe').getBoundingClientRect();"
                    f"return r.bottom-({deg}/90)*r.height;}})()")

    def line_deg():    # elevation the dashed line is drawn at
        return c.js("(function(){var f=document.querySelector('#zmap .zframe'),y=+document.getElementById('ztgt').getAttribute('y1');"
                    "return Math.round((+f.getAttribute('y')+(+f.getAttribute('height'))-y)/(+f.getAttribute('height'))*900)/10;})()")

    try:
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
        c.call("Page.navigate", url=url)
        c.wait_for("document.getElementById('zh') && document.getElementById('zh').getAttribute('visibility')==='visible'"
                   " && !/off/.test(document.getElementById('zh').getAttribute('class'))", 5)
        c.js("document.querySelector('#zmap .zframe').scrollIntoView({block:'center'})")
        time.sleep(0.3)
        check("handle: shown at the reported +45.0°", c.js("document.getElementById('zh').getAttribute('aria-valuenow')") == "45.0",
              str(c.js("document.getElementById('zh').getAttribute('aria-valuenow')")))
        hit = c.js("(function(){var r=document.querySelector('#zh .zhhit').getBoundingClientRect();return [r.width,r.height];})()")
        check("handle: hit area >= 44 x 44 px", hit[0] >= 44 and hit[1] >= 44, str(hit))
        a = c.js("['role','tabindex','aria-valuemin','aria-valuemax'].map(n=>document.getElementById('zh').getAttribute(n))")
        check("handle: slider role, focusable, travel 0..90", a == ["slider", "0", "0", "90"], str(a))

        # keyboard: two Page Downs from 45 -> 35.0 within 1 s
        c.js("document.getElementById('zh').focus()")
        n0 = sets()
        t0 = time.monotonic()
        key("PageDown", 34)
        key("PageDown", 34)
        dt = c.wait_for("/^applied: target 35.000/.test(document.getElementById('elres').textContent)", 2)
        check("keyboard: two Page Downs from 45 -> 35.0 applied within 1 s",
              dt is not None and time.monotonic() - t0 <= 1.0 + 0.1, f"{dt and round(dt, 2)} s, {sets() - n0} sets: {res()}")
        time.sleep(0.4)
        n0 = sets()
        key("ArrowUp", 38)
        c.wait_for("/^applied: target 35.100/.test(document.getElementById('elres').textContent)", 2)
        check("keyboard: Arrow Up -> +0.1° (35.1)", res().startswith("applied: target 35.100") and sets() - n0 == 1, res())

        # Esc with no drag does nothing
        n0 = sets()
        key("Escape", 27)
        time.sleep(0.4)
        check("Esc with no drag: nothing sent, target unchanged", sets() == n0 and line_deg() == 35.1, str(line_deg()))

        # holding still sends nothing
        hx, hy = handle_xy()
        n0 = sets()
        mouse("mousePressed", hx, hy)
        for _ in range(20):                      # 2 s
            mouse("mouseMoved", hx, hy)
            time.sleep(0.1)
        mouse("mouseReleased", hx, hy)
        time.sleep(0.4)
        check("drag: holding still sends nothing", sets() == n0, f"{sets() - n0} sent")

        # a 2 s drag from 35.1 down to 10: at most 9 requests, none rate-limited, final value within 1 s
        hx, hy = handle_xy()
        y0, y1 = hy, y_of(10.0)
        n0 = sets()
        # record when the page sends each request (wraps fetch for /api/test-el only)
        c.js("""window.__elSends=[];if(!window.__elWrapped){window.__elWrapped=1;var f0=window.fetch;
                window.fetch=function(u,o){if(/test-el/.test(u))window.__elSends.push(performance.now());return f0.apply(this,arguments);};}""")
        mouse("mousePressed", hx, y0)
        steps = 40
        td = time.monotonic()
        for i in range(1, steps + 1):
            mouse("mouseMoved", hx, y0 + (y1 - y0) * i / steps)
            time.sleep(max(0.0, td + 2.0 * i / steps - time.monotonic()))
        drag_s = time.monotonic() - td
        label = c.js("document.getElementById('zhlab').getAttribute('visibility')")
        c.shot(outdir / "console-drag-handle-light.png")
        mouse("mouseReleased", hx, y1)
        t0 = time.monotonic()
        dt = c.wait_for("/^applied: target 10.000/.test(document.getElementById('elres').textContent)", 2)
        time.sleep(0.4)
        n = sets() - n0
        lt = Path(log).read_text(errors="replace")
        check("drag: readout shown while dragging", label == "visible", str(label))
        gaps = c.js("(function(){var t=window.__elSends,g=[];for(var i=1;i<t.length;i++)g.push(t[i]-t[i-1]);return g;})()") or []
        check("drag: 2 s drag sends 2..9 requests", 2 <= n <= 9, f"{n} sent over {drag_s:.2f} s")
        check("drag: requests at least 260 ms apart", gaps and min(gaps) >= 259,
              f"min gap {gaps and round(min(gaps))} ms over {len(gaps) + 1} sends")
        check("drag: final value 10.0 applied within 1 s of release", dt is not None and dt <= 1.0, f"{dt and round(dt, 2)} s: {res()}")
        check("drag: no rate-limited increase on the board", "rate-limited 0)" in lt or "rate-limited" not in lt,
              [l for l in lt.splitlines() if "rate-limited" in l][-1:].__str__())
        dt = c.wait_for("document.getElementById('zel').textContent==='+10.0°'", 2)
        check("drag: cursor stays the board's report and arrives at +10.0°", dt is not None, c.text("zel"))

        # drag past the travel clamps at 0.0
        hx, hy = handle_xy()
        bottom = c.js("document.querySelector('#zmap .zframe').getBoundingClientRect().bottom")
        mouse("mousePressed", hx, hy)
        for i in range(1, 6):
            mouse("mouseMoved", hx, hy + (bottom + 120 - hy) * i / 5)
            time.sleep(0.05)
        mouse("mouseReleased", hx, bottom + 120)
        c.wait_for("/^applied: target 0.000/.test(document.getElementById('elres').textContent)", 2)
        check("drag: past the travel clamps at 0.0", res().startswith("applied: target 0.000"), res())
        time.sleep(0.4)

        # Esc during a drag: the pending value is never sent, line back to the confirmed target
        hx, hy = handle_xy()
        n0 = sets()
        mouse("mousePressed", hx, hy)
        mouse("mouseMoved", hx, y_of(20.0))        # sent at once (last send > 260 ms ago)
        mouse("mouseMoved", hx, y_of(40.0))        # pending: inside the 260 ms gap
        key("Escape", 27)
        mouse("mouseReleased", hx, y_of(40.0))
        time.sleep(1.0)
        lt = Path(log).read_text(errors="replace")
        check("Esc during a drag: 40 never sent", sets() - n0 == 1 and "40.000" not in lt.split("TESTEL")[-1],
              f"{sets() - n0} sent")
        check("Esc during a drag: line back at the confirmed 20.0", line_deg() == 20.0, str(line_deg()))

        # no reply: Not applied within 1 s, line back to the confirmed target
        board_cmd("stop")
        time.sleep(0.2)
        hx, hy = handle_xy()
        mouse("mousePressed", hx, hy)
        mouse("mouseMoved", hx, y_of(50.0))
        mouse("mouseReleased", hx, y_of(50.0))
        t0 = time.monotonic()
        dt = c.wait_for("/^Not applied/.test(document.getElementById('elres').textContent)", 3)
        check("no reply: 'Not applied' within 1 s", dt is not None and dt <= 1.0, f"{dt and round(dt, 2)} s: {res()}")
        check("no reply: line back at the confirmed 20.0", line_deg() == 20.0, str(line_deg()))
        dt = c.wait_for("/off/.test(document.getElementById('zh').getAttribute('class'))"
                        " && document.getElementById('zh').getAttribute('tabindex')==='-1'"
                        " && document.getElementById('elset').disabled", 6)
        check("board stopped: handle disabled with the field", dt is not None,
              str(c.js("[document.getElementById('zh').getAttribute('class'), document.getElementById('elset').disabled]")))
        board_cmd("start")
        c.wait_for("!/off/.test(document.getElementById('zh').getAttribute('class'))", 6)
        time.sleep(0.3)

        # key at the top of the travel sends nothing
        c.js("document.getElementById('elin').value='90'")
        c.js("document.getElementById('elset').click()")
        c.wait_for("/^applied: target 90.000/.test(document.getElementById('elres').textContent)", 2)
        time.sleep(0.4)
        c.js("document.getElementById('zh').focus()")
        n0 = sets()
        key("PageUp", 33)
        key("ArrowUp", 38)
        time.sleep(0.5)
        check("keyboard: at 90 a key up sends nothing", sets() == n0, f"{sets() - n0} sent")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "dark"}])
        time.sleep(0.3)
        c.js("document.getElementById('zh').focus()")
        c.shot(outdir / "console-drag-handle-dark.png")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
    finally:
        stop_pair(board, bridge)


def ext_switch_checks(c, outdir, tmpdir, key):
    """add-switchable-ext-source 3.2: the Simulator | Real encoder switch on a
    switchable fake board (make EXT_SWITCH=1 DIAG=extfe: boots on the simulator)."""
    board, bridge, url, log = start_pair(tmpdir, key, BOARD_PORT + 4, HTTP_PORT + 4, ["--ext-switch", "sim"], "extsw")

    def board_cmd(cmd):
        board.stdin.write(cmd + "\n")
        board.stdin.flush()

    pressed = lambda: c.js("[document.getElementById('extsim').getAttribute('aria-pressed'),"
                           "document.getElementById('extreal').getAttribute('aria-pressed')]")
    disabled = lambda: c.js("[document.getElementById('extsim').disabled, document.getElementById('extreal').disabled]")
    try:
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
        c.call("Page.navigate", url=url)
        c.wait_for("!document.getElementById('extsw').hidden && document.getElementById('stitle').textContent==='Running'", 5)
        time.sleep(0.3)
        check("ext switch: shown with the simulator selected", visible(c, "extsw") and pressed() == ["true", "false"],
              str(pressed()))
        check("ext switch: BENCH: simulator badge shown", visible(c, "exttest") and "BENCH: simulator" in c.text("exttest"))
        check("ext switch: disabled while running, says why", disabled() == [True, True]
              and c.text("exthint") == "Switch only while tripped", f"{disabled()} {c.text('exthint')}")
        small = c.js("""['extsim','extreal'].map(i=>{var r=document.getElementById(i).getBoundingClientRect();return [i,r.width,r.height]})
                        .filter(x=>x[1]<44||x[2]<44)""")
        check("ext switch: both buttons >= 44 x 44 px", not small, str(small))
        n0 = Path(log).read_text(errors="replace").count("EXTSRC")
        c.js("document.getElementById('extreal').click()")
        time.sleep(0.4)
        check("ext switch: a click while running sends nothing", Path(log).read_text(errors="replace").count("EXTSRC") == n0)

        board_cmd("distance 0.5")                         # trip: the channels disagree
        c.wait_for("document.getElementById('stitle').textContent!=='Running'", 5)
        board_cmd("distance 0")
        c.wait_for("!document.getElementById('extreal').disabled", 3)
        check("ext switch: enabled while tripped", disabled() == [False, False], f"{disabled()} {c.text('exthint')}")
        c.js("document.getElementById('extres').textContent=''")
        c.js("document.getElementById('extreal').click()")
        dt = c.wait_for("/^applied/.test(document.getElementById('extres').textContent)", 2)
        check("ext switch: switch to the real encoder applied within 1 s", dt is not None and dt <= 1.0,
              f"{dt and round(dt, 2)} s: {c.text('extres')}")
        dt = c.wait_for("document.getElementById('extreal').getAttribute('aria-pressed')==='true'", 2)
        check("ext switch: shows Real encoder from the board's status, badge gone",
              dt is not None and not visible(c, "exttest"), str(pressed()))
        dt = c.wait_for("/External encoder switched to the real encoder/.test(document.getElementById('events').textContent)", 2.5)
        check("ext switch: events list the switch", dt is not None, c.text("events")[:120])
        c.shot(outdir / "console-ext-switch-light.png")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "dark"}])
        c.js("document.getElementById('extsim').click()")
        c.wait_for("document.getElementById('extsim').getAttribute('aria-pressed')==='true'", 3)
        time.sleep(0.3)
        c.js("document.getElementById('extsw').scrollIntoView({block:'center'})")
        c.shot(outdir / "console-ext-switch-dark.png")
        c.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "light"}])
    finally:
        stop_pair(board, bridge)


def plain_zone_checks(c, outdir, tmpdir, key):
    """add-manual-elevation-test-input 5.2, spec "Control hidden on a normal
    build": a plain zone board shows no badge and no control."""
    board, bridge, url, log = start_pair(tmpdir, key, BOARD_PORT + 2, HTTP_PORT + 2, ["--zone", "0", "40"], "zone")
    try:
        c.call("Page.navigate", url=url)
        c.wait_for("!document.getElementById('zsec').hidden && document.getElementById('zel').textContent!=='—'", 5)
        time.sleep(0.5)
        check("zone build: zone panel shown", visible(c, "zmap"))
        check("zone build: no badge, no control", not visible(c, "ztest") and not visible(c, "elform")
              and not visible(c, "elres") and "TEST" not in c.js("document.body.innerText"))
        check("zone build: no encoder switch, no BENCH badge", not visible(c, "extsw") and not visible(c, "exttest"))
        check("zone build: no drag handle", c.js("document.getElementById('zh').getAttribute('visibility')") == "hidden")
        check("zone build: map not clickable", "settable" not in (c.js("document.getElementById('zmap').getAttribute('class')") or ""))
        code = c.js("""fetch('/api/test-el',{method:'POST',headers:{'X-SE-Token':location.hash.slice(1),
                       'Content-Type':'application/json'},body:'{"deg":30}'}).then(r=>r.status)""")
        check("zone build: POST /api/test-el -> 409", code == 409, str(code))
        time.sleep(0.3)
        check("zone build: nothing reached the board",
              c.text("notapplied") == "0" and "TESTEL" not in Path(log).read_text(errors="replace"), c.text("notapplied"))
        c.shot(outdir / "console-zone-no-test-control.png")
    finally:
        stop_pair(board, bridge)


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

        # ---------------------------------------------------------- manual elevation (test build)
        manual_el_checks(c, outdir, tmp.name, key)
        drag_handle_checks(c, outdir, tmp.name, key)
        ext_switch_checks(c, outdir, tmp.name, key)
        plain_zone_checks(c, outdir, tmp.name, key)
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
