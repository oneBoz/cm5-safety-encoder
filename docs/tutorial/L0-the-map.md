# L0: The map

[Overview](index.html) (open locally) · **L0** · [L1 →](L1-hear-the-board.md)

## Goal

Know what is on the desk, what talks to what, and the path from "power on" to
"the safety monitor is running", before touching anything.

## You need

- **Compute Module 5** on the **CM5 IO board**, with eMMC (the board's built-in storage).
- **Raspberry Pi Debug Probe**, and its 3-pin lead for the CM5's debug UART.
- **The kit's USB-C power supply.** Never power the CM5 from the Mac.
- **Realtek USB Ethernet adapter** (RTL815x). It plugs directly into a CM5 USB
  port, with no hub.
- **An Ethernet cable**, and a Mac with an Ethernet port or adapter, set to `192.168.2.44/24`
  ([setup-mac.md §4](../setup-mac.md)).
- **The Mac set up as in [setup-mac.md §2–§3](../setup-mac.md):**
  - the Arm toolchain;
  - this repo, with `../circle` and `../tftpboot` beside it;
  - the Python venv (`tools/.venv`).
- **Not yet:** the encoder and the relay. They arrive in L7, with
  [wiring.html](../wiring.html).

## Concept

**This is an educational demonstrator, not a certified safety device.** It
follows the habits of real safety work: a defined safe state, fail-safe
outputs, diagnostics and latched trips. But nothing here is certified, and it
must not protect people or machines.

Everything the board runs starts from power-on, in four stages. Each stage
hands over to the next, and each one is a lesson:

```
 POWER ON
    |
    v
 +--------------------+      +--------------------------------------+
 | 1. Pi 5 bootloader |----->| eMMC partition 1 ("bootfs", FAT)     |
 |    (in EEPROM)     |      |  config.txt: [pi5] kernel=u-boot.bin  |
 +--------------------+      +--------------------------------------+
    |
    v
 +----------------------------------------------------------------+
 | 2. U-Boot  (L2)            talks on the debug UART (L1)         |
 |    loads settings, counts down 3 s, then runs "bootcmd":       |
 |      fatload mmc 0:1 0x80000 safety-encoder.img                |
 |      bootcircle 0x80000                                        |
 |    or, by hand:  usb start; tftp 0x80000 <file>; bootcircle    |
 +----------------------------------------------------------------+
    |
    v
 +----------------------------------------------------------------+
 | 3. A Circle program (L3)   your C++ code, no operating system  |
 |    kernel_2712.img, built on the Mac                           |
 +----------------------------------------------------------------+
    |
    v
 +----------------------------------------------------------------+
 | 4. The safety monitor (L7) is one such Circle program:         |
 |    core 1 runs the 1 ms safety cycle, core 0 the rest          |
 +----------------------------------------------------------------+
```

And the cables, which are the other half of the picture:

```
            Mac  ("the station")
   +---------------------------------+
   | USB  <---- Debug Probe ---------+---- 3-pin lead --> CM5 debug UART   (L1, L4)
   | en7 192.168.2.44  <---- Ethernet cable ----> Realtek USB adapter      (L5)
   +---------------------------------+               (in a CM5 USB port)

   CM5 onboard RJ45 (eth0) ---> encoder network 192.168.3.x    (L5, L7)
   CM5 40-pin header --------> SSI encoder, relay driver        (L7)
```

The ladder:

| Lesson | You learn | First visible result |
|---|---|---|
| L1 | the UART | U-Boot's text on your screen |
| L2 | U-Boot | the board's settings, read with `printenv` |
| L3 | Circle | the green ACT LED flashing from your own build |
| L4 | the UART both ways | the board answering a line you typed |
| L5 | Ethernet | `ping 192.168.2.49` answered by your program |
| L6 | the eMMC | your image booting with no cable plugged in |
| L7 | the safety monitor | `TRIP power-up`, and why `ack` is refused |

## Do it

1. Lay the hardware out as in the second diagram. Don't connect power yet.
2. On the Mac, check the Ethernet address:

   ```sh
   ifconfig en7 | grep -E "inet |status"
   ```

   Your adapter may have a different name than `en7`: list them with
   `networksetup -listallnetworkservices`.
3. Check that the toolchain is found:

   ```sh
   ls ~/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/bin/aarch64-none-elf-g++
   ```

## You should see

```
	inet 192.168.2.44 netmask 0xffffff00 broadcast 192.168.2.255
	status: active
```

`status: active` appears only while the cable is plugged in at both ends and
the board is powered. Before L1 it may say `inactive`, and that's fine.

## If not

- **No `inet 192.168.2.44`** -> the adapter isn't set up -> follow
  [setup-mac.md §4](../setup-mac.md).
- **Toolchain not found** -> it isn't installed in that folder ->
  [setup-mac.md §2](../setup-mac.md).

## Safety note

A safety device starts with a map. If you can't say which cable carries what,
you can't say what happens when one is unplugged. Keep this map open while you
work.

## Check yourself

1. Which program decides what the CM5 runs after power-on: the Pi bootloader,
   U-Boot, or Circle?
2. Why are there two Ethernet ports, and which one goes to the Mac?

<details><summary>Answers</summary>

1. U-Boot, through its `bootcmd` setting. The Pi bootloader only starts
   U-Boot, as `config.txt` tells it to.
2. One per network: the onboard RJ45 for the encoder, and the Realtek USB
   adapter for the Mac. Keeping the encoder data on its own network is a
   safety choice (L5).

</details>
