# L5: Ethernet, in U-Boot and in Circle

[← L4](L4-uart.md) · **L5** · [L6 →](L6-make-it-permanent.md)

## Goal

Run a Circle program with **two independent network stacks**, one per
Ethernet port, give them fixed addresses, and get an answer to `ping` from
the Mac. This is the same structure the safety monitor uses.

## You need

- L3: you can build a sample and boot it with `tftp` + `bootcircle`.
- L4: you can read the board's log.

## Concept

The CM5 has two Ethernet ports, and they have different names at each stage:

| Physical port | U-Boot calls it | Circle calls it | Used for |
|---|---|---|---|
| IO board RJ45 (onboard) | `eth0` | net device **0** | encoder network `192.168.3.x` |
| Realtek USB adapter | `eth1` (after `usb start`) | net device **1** | Mac network `192.168.2.x` |

U-Boot's networking is tiny: enough to `tftp` a file at `192.168.2.48`, and
then it's gone. Circle brings its own full TCP/IP stack (`CNetSubSystem`),
and a program can create one **per port**. Each has its own address and
sockets, and there's no routing between them:

```
 Mac 192.168.2.44 ---- Realtek (net dev 1) ---- CNetSubSystem m_Net1  192.168.2.49
                                                    (ping, UDP status, ...)
 encoder 192.168.3.10 -- RJ45 (net dev 0) ----- CNetSubSystem m_Net0  192.168.3.49
                                                    (encoder data only)
```

The order matters: Circle numbers ports as it finds them. The onboard port
is set up **before** USB (`CNetDevice::InitializeOnBoardDevice()`), so it
becomes device 0. Otherwise the USB adapter would be found first and the
numbers would swap.

The sample `46-dualethernet` was written for exactly this board, but it
assumes a screen and a DHCP server, so it needs three changes here:
- **It sets up an HDMI screen first, and gives up if that fails.** With no
  display, it stops silently before it ever logs a line. Change: make the
  screen step non-fatal.
- **It logs to the screen**, through a serial port that isn't the debug UART.
  Change: log to device 10, the Debug Probe's UART, as in L4.
- **It asks for addresses by DHCP**, and the Mac-to-board cable has no DHCP
  server, so it would wait forever. Change: give both stacks fixed addresses.

## Do it

1. Copy the sample next to the others, so its `Makefile` still finds Circle:

   ```sh
   cd ../circle/sample
   cp -R 46-dualethernet my-dualethernet
   cd my-dualethernet
   ```

2. Edit `kernel.cpp`. First, the addresses, at the top:

   ```cpp
   static const char FromKernel[] = "kernel";

   // Fixed addresses, because the Mac-to-board cable has no DHCP server.
   static const u8 IP0[]  = {192, 168, 3, 49};   // onboard eth0 (encoder network)
   static const u8 IP1[]  = {192, 168, 2, 49};   // USB adapter (Mac network)
   static const u8 Mask[] = {255, 255, 255, 0};
   ```

   In the constructor, add the serial line and change the two stacks:

   ```cpp
   	m_Serial (0, FALSE, 10),	// debug UART (Debug Probe), polled
   	m_Timer (&m_Interrupt),
   	...
   	m_Net0 (IP0, Mask, 0, 0, "eth0", NetDeviceTypeEthernet, 0),
   	m_Net1 (IP1, Mask, 0, 0, "eth1", NetDeviceTypeEthernet, 1)
   ```

   In `Initialize()`, replace the screen block
   `if (bOK) { bOK = m_Screen.Initialize (); }` with:

   ```cpp
   	m_Screen.Initialize ();		// no display on the bench; a failure here must not stop us
   ```

   and, further down, the `if (pTarget == 0) { ... }` block with:

   ```cpp
   		pTarget = &m_Serial;	// always log to the debug UART
   ```

3. Build, serve and boot it as in L3:

   ```sh
   make
   # in the repo, in its own terminal:
   tools/.venv/bin/python tools/host/tftpd.py --root ../circle/sample/my-dualethernet
   ```

   ```
   U-Boot> usb start
   U-Boot> tftp 0x80000 kernel_2712.img
   U-Boot> bootcircle 0x80000
   ```

4. From the Mac:

   ```sh
   ping -c 3 192.168.2.49
   ```

5. Unplug the cable at the adapter for a few seconds, then plug it back in, and
   watch the log and `ping`.

## You should see

Recorded on this board on 2026-12-07:

```
Starting kernel ...

Host not halted after 16000 microseconds.
logger: Circle 51 started on Compute Module 5 4GB (AArch64)
...
00:00:00.98 ucdceth: MAC address is 00:E0:4C:68:02:95
00:00:00.98 xhciroot: Port 3: Device configured
00:00:00.99 kernel: Compile time: Dec  7 2026 16:36:41
00:00:00.99 kernel: 2 net device(s) available
00:00:01.00 kernel: eth0: MAC unknown, IP not assigned
00:00:01.00 kernel: eth1: MAC unknown, IP not assigned
00:00:01.01 macb: Link is down
00:00:06.01 kernel: eth0: MAC 2C:CF:67:DF:7F:72, IP not assigned
00:00:06.01 kernel: eth1: MAC 00:E0:4C:68:02:95, IP 192.168.2.49
```

Every 5 seconds, both stacks report again. The MAC addresses match U-Boot's
`ethaddr`/`eth1addr` settings. `eth0` says `IP not assigned` because nothing
is plugged into the RJ45 (`macb: Link is down`): a stack only takes its
address once its link is up. Plug the RJ45 into a switch or a second Mac
adapter, and it shows `192.168.3.49`.

On the Mac:

```
64 bytes from 192.168.2.49: icmp_seq=0 ttl=64 time=0.955 ms
64 bytes from 192.168.2.49: icmp_seq=1 ttl=64 time=0.614 ms
64 bytes from 192.168.2.49: icmp_seq=2 ttl=64 time=0.577 ms
```

With the cable out for about 5 seconds, `ping` showed `Request timeout` for
15 seconds (the link and the Mac's address cache take a while to recover),
then answered again. Meanwhile the board kept reporting
`eth1: ... IP 192.168.2.49`: the stack never lost its configuration.

## If not

- **Nothing in the log after `Starting kernel ...`, and no ping** -> the
  screen step is still fatal (with no display, the sample stops at once), or
  the logger still targets the screen or another serial port -> check every
  edit in step 2.
- **`IP not assigned` on the port whose cable *is* plugged in** -> the stack
  is still waiting for DHCP -> check that `m_Net0`/`m_Net1` take `IP0`/`IP1`.
  (On a port with no cable, `IP not assigned` is normal.)
- **`ping`: `Host is down` / no reply, though the log shows the IP** -> the
  cable is in the RJ45 (net device 0, `192.168.3.49`), not the adapter ->
  move it.
- **Device numbers swapped** (the adapter's MAC on `eth0`) -> the onboard
  port wasn't set up before USB -> keep `InitializeOnBoardDevice()` before
  `m_USBHCI.Initialize()`.
- **`make` fails with a `Rules.mk` error** -> the copy isn't inside
  `circle/sample/` -> copy it there. An absolute `CIRCLEHOME` path breaks
  on folder names with spaces.

## Safety note

The monitor uses the same layout. Encoder data comes in on **its own
network** (the RJ45), and the operator's Mac only sees status on the other
one. A busy or faulty frontend network can't delay or forge encoder data.
Addresses are **fixed** in `core/config.h`: there's no DHCP server to fail,
time out, or hand out a surprise address.

## Check yourself

1. In U-Boot the adapter is `eth1`. Why is it net device 1 in Circle too?
2. What happens to stack 1's sockets when cable 0 is unplugged?

<details><summary>Answers</summary>

1. Because the program sets up the onboard port first, so it becomes device
   0. The two numbers agree only because of that order; nothing links U-Boot's
   names to Circle's.
2. Nothing. The stacks are independent: separate addresses, sockets and
   links.

</details>
