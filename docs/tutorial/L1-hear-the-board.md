# L1: Hear the board

[← L0](L0-the-map.md) · **L1** · [L2 →](L2-drive-uboot.md)

## Goal

See every word the CM5 says at power-on on your Mac, through the Debug Probe,
with no code at all.

## You need

- L0's hardware: the CM5 on its IO board, the Debug Probe and the USB-C supply.
- A terminal on the Mac.

## Concept

A **UART** is the simplest serial link: one wire to send (TX), one to receive
(RX), and a shared ground. Both ends agree on a speed in advance. Here that's
**115200 baud, 8 data bits, no parity, 1 stop bit ("115200 8N1")**. There is
no clock wire and no handshake, so if the speeds differ you see garbage.

The CM5 has a dedicated **debug UART**: a small 3-pin connector, separate from
the 40-pin header. Every stage of the boot chain prints on it, one after
another, on the same wire:

```
 CM5 debug UART (3 pins: TX, RX, GND)
        |
        v
 Debug Probe  --USB-->  Mac:  /dev/cu.usbmodemXXXX
        |
   one wire, four speakers, in turn:
     1. Pi bootloader   "Boot mode: SD ... Loading 'u-boot.bin'"
     2. ARM firmware     "NOTICE:  BL31: ..."
     3. U-Boot           "U-Boot 2026.07 ...  Hit any key to stop autoboot"
     4. Circle program   "logger: Circle 51 started ..."  (L3, L4)
```

## Do it

1. Plug the Debug Probe's 3-pin UART lead into the CM5 IO board's debug UART
   connector, and its USB into the Mac. Leave the CM5 unpowered.
2. Find the probe's port:

   ```sh
   ls /dev/cu.usbmodem*
   ```

3. Open a plain serial terminal on it. `screen` is built into macOS:

   ```sh
   screen /dev/cu.usbmodem11102 115200        # use your port name
   ```

   To quit `screen` later, press **Ctrl-A**, then **K**, then **y**.
4. Plug the USB-C supply into the CM5 and watch the terminal.
5. Quit `screen`. From now on, use the project's serial monitor. It owns the
   port, saves everything to a log file, and lets scripts send lines too (L4):

   ```sh
   tools/.venv/bin/python tools/host/serialmon.py        # own terminal window
   tail -f ../run/serial.log                             # watch, in another window
   ```

## You should see

Recorded on 2026-12-07, U-Boot `2026.07-g29ac9eb0e3a9-dirty`. Times differ
on every boot, and many bootloader lines are left out (`...`):

```
  4.49 Boot mode: SD (01) order f246
  ...
  4.42 type: 32 lba: 16384 'mkfs.fat' ' bootfs     ' clusters 1032412 (1)
  ...
  4.01 Read config.txt bytes      784 hnd 0x3d1ea
  ...
  5.19 Loading 'u-boot.bin' to 0x00000000 offset 0x80000
  5.28 Read u-boot.bin bytes   898336 hnd 0x3cb0e
  ...
  5.30 MESS:00:00:05.300781:0: Starting OS 5300 ms
NOTICE:  BL31: v2.6(release):v2.6-240-gfc45bc492
NOTICE:  BL31: Built : 12:55:13, Dec  4 2024

U-Boot 2026.07-g29ac9eb0e3a9-dirty (Sep 03 2026 - 16:19:24 +0800)

DRAM:  4 GiB
RPI Compute Module 5 (0xc04180)
Core:  54 devices, 16 uclasses, devicetree: board
MMC:   mmc@fff000: 0, mmc@1100000: 1
Loading Environment from FAT... OK
In:    serial,usbkbd
Out:   serial,vidconsole
Err:   serial,vidconsole
PCIe BRCM: link down
PCIe BRCM: link up, 5.0 Gbps x4 (!SSC)
Net:   eth0: ethernet@100000
Hit any key to stop autoboot:  0
```

"Boot mode: SD" is correct, even though the board has no SD card: the eMMC
appears to the bootloader as its SD interface. After the countdown, U-Boot
loads and starts the board's program, and that program's own lines follow
(L3 explains them).

## If not

- **Nothing at all** -> the probe lead is on the wrong connector, or the
  board has no power -> use the IO board's 3-pin debug UART connector, not the
  40-pin header, and check the USB-C supply.
- **Garbage characters** -> wrong speed -> it must be exactly `115200`.
- **`Cannot open line` / "port busy"** -> another program owns the port (a
  second `screen`, `serialmon.py`, or `flash.py`) -> only one program at a time
  can open it: close the other one.
- **The log has lines like `Hit any key ...: 3Hit any key ...: 2` run
  together** -> that's normal: U-Boot redraws its countdown on the same line
  with escape codes and never ends it with a newline. A script that waits
  for that text must match bytes, not whole lines (L6's tools do).

## Safety note

The debug UART is the board's **only voice that works before any network
does**. Every fault report, and later the only way to acknowledge a trip (L4,
L7), goes through this wire. Keep `serialmon.py` logging whenever the board
is powered: the log is your evidence of what happened.

## Check yourself

1. Why does garbage appear if one side runs at 9600 and the other at 115200?
2. Which of the four "speakers" printed `Hit any key to stop autoboot`?

<details><summary>Answers</summary>

1. A UART has no clock wire. The receiver times each bit by the agreed speed,
   so at the wrong speed it samples the wrong moments.
2. U-Boot. The lines before it come from the Pi bootloader and the ARM
   firmware (BL31).

</details>
