# L3: Your first Circle program

[← L2](L2-drive-uboot.md) · **L3** · [L4 →](L4-uart.md)

## Goal

Build a Circle sample on the Mac, send it to the board over Ethernet, and
watch the board's green **ACT LED** flash 10 times, driven by code you built.

## You need

- L2: you can reach `U-Boot>`.
- The Ethernet cable from the Mac (`192.168.2.44`) to the **Realtek USB
  adapter** in a CM5 USB port. Not the IO board's own RJ45 socket.
- `../circle` built once for the CM5
  ([bringup.md §3](../bringup.md#3-circle-multicore-build-one-time)).

## Concept

**Circle** is a C++ library for writing *bare-metal* programs for Raspberry
Pi. There's no Linux and no operating system: your program *is* the only
software running. You get drivers (GPIO, UART, USB, Ethernet, timers) as
C++ classes, and a fixed shape for every program:

| File | What it holds |
|---|---|
| `main.cpp` | creates `CKernel`, calls `Initialize()`, then `Run()` |
| `kernel.h` | the `CKernel` class: one member per device you use |
| `kernel.cpp` | `Initialize()`: bring devices up, in order. `Run()`: your program's loop |
| `Makefile` | names your `.o` files and includes Circle's `Rules.mk` |

`make` builds them with the cross-compiler `aarch64-none-elf-g++`, using the
settings in `circle/Config.mk` (`RASPPI = 5`, `AARCH = 64`). The result is one
file, **`kernel_2712.img`**: your code plus the Circle library, ready to run.

"2712" is the Pi 5 / CM5 chip (BCM2712). That `.img` is what U-Boot loads.
The project's own firmware is the same kind of file, renamed `k.img` or
`safety-encoder.img`.

How it gets to the board, without touching the eMMC:

```
 Mac: tftpd.py serves the sample's folder on UDP port 69
          |
          |  Ethernet: Mac en7 ---- Realtek USB adapter
          v
 U-Boot>  usb start                               (bring the USB adapter up)
 U-Boot>  tftp 0x80000 kernel_2712.img            (download into memory)
 U-Boot>  bootcircle 0x80000                      (jump to it)
```

Nothing is written to the eMMC. A power-cycle brings back the board's normal
program.

## Do it

1. Build the sample (`01-gpiosimple`):

   ```sh
   export PATH=~/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/bin:$PATH
   cd ../circle/sample/01-gpiosimple
   make
   ls -l kernel_2712.img
   ```

2. Read `kernel.cpp`. The `Run()` function is the whole program: switch the
   ACT LED on, wait, off, wait, 10 times, then return `ShutdownReboot`. (Its
   audio pins drive a headphone jack the CM5 IO board doesn't have, so ignore
   them.)
3. In a new terminal, serve that folder over TFTP. Leave it running:

   ```sh
   cd <this repo>
   tools/.venv/bin/python tools/host/tftpd.py --root ../circle/sample/01-gpiosimple
   ```

4. In `serialmon.py`, power-cycle the board, stop the countdown (L2), then type:

   ```
   usb start
   tftp 0x80000 kernel_2712.img
   bootcircle 0x80000
   ```

   If `tftp` ends with `ARP Retry count exceeded`, type the `tftp` line once
   more (see *If not*).
5. Watch the ACT LED on the IO board.

## You should see

Recorded on this board on 2026-12-07 (`01-gpiosimple`, 66216 bytes):

```
U-Boot> usb start
starting USB...
USB XHCI 1.10
USB XHCI 1.10
Bus usb@200000: 1 USB Device(s) found
Bus usb@300000: 2 USB Device(s) found
       scanning usb for storage devices... 0 Storage Device(s) found
U-Boot> tftp 0x80000 kernel_2712.img
r8152: link up, 1 Gbps full duplex
Using r8152_eth device
TFTP from server 192.168.2.44; our IP address is 192.168.2.48
Filename 'kernel_2712.img'.
Load address: 0x80000
Loading: *##################################################  64.7 KiB
	 140.6 KiB/s
done
Bytes transferred = 66216 (102a8 hex)
U-Boot> bootcircle 0x80000
PSCI: v1.1
Starting Circle at 0x80000 (DTB 0x2efec100)

Starting kernel ...

Host not halted after 16000 microseconds.
```

The `tftpd.py` window shows a line with `RRQ kernel_2712.img`. After
`Starting kernel ...` the serial console goes **quiet**: this sample prints
nothing, and only the LED shows it working. (Ignore `Host not halted`: it's
a harmless message from the USB controller as U-Boot hands over.) The **ACT
LED flashes 10 times**.

About 10 seconds later the program returns `ShutdownReboot`. The board
restarts and runs L1's whole boot chain again: `BOOTSYS`, `BOOTLOADER`,
U-Boot, then its normal program from the eMMC.

## If not

- **`tftp` returns at once with no output** -> USB isn't started (L2's
  question 2) -> type `usb start` first.
- **`Waiting for Ethernet connection... unable to connect`, then
  `Rx: failed to receive: -5`; on the Mac, `netstat -I en7` shows 0 packets
  in** -> the cable is in the IO board's RJ45 (U-Boot's `eth0`) -> move it to
  the Realtek USB adapter.
- **`ARP Retry count exceeded; starting again`, just after `usb start`** ->
  the link has only just come up, and the first address lookups were missed
  -> run the same `tftp` line again. The second try works. (`flash.py`
  retries the same way.)
- **`File not found`** -> `tftpd.py` is serving another folder -> check its
  `--root`.
- **`tftpd.py`: address already in use** -> another TFTP server is running
  (or `flash.py`) -> stop it first.

## Safety note

Notice what U-Boot just did: it ran **whatever arrived over the cable**.
That's perfect for learning and dangerous for a safety device. Anything on
that cable could decide what the machine runs. That's why the finished
monitor boots only from the eMMC, with an image that was checked before it
was written there (L6).

## Check yourself

1. Where does the sample live while it runs: on the eMMC, or only in memory?
2. Why must a Circle image be loaded at `0x80000`?

<details><summary>Answers</summary>

1. Only in memory, at `0x80000`. `tftp` never writes to the eMMC, so a
   power-cycle forgets it.
2. A Circle program is linked to run from that address; it's where the code
   expects to find itself. (`circle_addr=0x80000` in U-Boot's settings
   records the same fact.)

</details>
