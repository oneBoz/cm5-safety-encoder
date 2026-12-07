# L2: Drive U-Boot (look, don't touch)

[← L1](L1-hear-the-board.md) · **L2** · [L3 →](L3-first-circle-app.md)

## Goal

Stop U-Boot's countdown, reach the `U-Boot>` prompt, and read how the board
is set to boot, **without changing anything**.

## You need

- L1 working, with `serialmon.py` running in a terminal you can type into.

## Concept

**U-Boot** is a small program that the Pi bootloader starts. Its job is to
load *your* program into memory and jump to it. It has a command line, and a
set of named **settings** (the *environment*, stored in `uboot.env` on the
eMMC's FAT partition).

Every boot, U-Boot does the same three things:

```
 load settings (uboot.env)
        |
        v
 run "preboot"           extra start-up steps (here: maybe USB and a web loader)
        |
        v
 count down "bootdelay"  (3 s)  -- any key here -->  U-Boot> prompt (you, now)
        |
        v  (no key)
 run "bootcmd"           what the board boots by itself
```

**This board is shared with other projects.** Its settings decide what boots
for everyone. In this lesson you only *read*, so never type `setenv`,
`saveenv`, `env default` or `reset`. (`reset` doesn't even work here: it
hangs this board until a power-cycle.)

## Do it

1. With `serialmon.py` in the foreground, power-cycle the CM5. When
   `Hit any key to stop autoboot` appears, press **Enter**. You have 3 seconds.
2. At `U-Boot>`, type each of these, one at a time:

   ```
   version
   printenv bootcmd bootdelay preboot
   printenv ipaddr serverip ethact
   fatls mmc 0:1 /
   help
   ```

3. Read all the settings with `printenv` (about 85 lines). This board's
   settings are also recorded in the repo, in
   [docs/board/uboot-env-after.txt](../board/uboot-env-after.txt).
4. Power-cycle to leave. The board then boots normally.

### The settings that matter, by group

| Group | Settings | Meaning on this board |
|---|---|---|
| What boots | `bootcmd`, `bootdelay=3` | `if fatload mmc 0:1 0x80000 safety-encoder.img; then bootcircle 0x80000; fi`: load our image from the eMMC and start it |
| Circle helpers | `circle_addr=0x80000`, `circle_tftp`, `circle_boot_tftp`, `circle_load` | ready-made ways to load a Circle image over TFTP or from the eMMC |
| Start-up | `preboot` → `circle_preboot` → `circle_netpreboot` → `web_preboot` | with `web_enable=0` (now) these do nothing, so **USB is not started** |
| Network | `ipaddr=192.168.2.48`, `serverip=192.168.2.44`, `ethact=eth1`, `net_usb` | U-Boot's own address, the Mac's address, and the USB adapter as the active port |
| Board | `fdtfile`, `board_name`, `serial#` | facts about this CM5. Don't change them |

A few words in those settings:
- `mmc 0:1` means device 0 (the eMMC), partition 1 (the FAT "bootfs").
- `0x80000` is the memory address a Circle program must be loaded at.
- `bootcircle` is a command added to this board's U-Boot to start a Circle
  program correctly.

## You should see

Recorded on this board (`version` on 2026-11-25; `printenv` lines as on
2026-12-07):

```
U-Boot> version
U-Boot 2026.07-g29ac9eb0e3a9-dirty (Sep 03 2026 - 16:19:24 +0800)

aarch64-linux-gnu-gcc (Ubuntu 11.4.0-1ubuntu1~22.04.3) 11.4.0
GNU ld (GNU Binutils for Ubuntu) 2.38
U-Boot> printenv bootcmd bootdelay preboot
bootcmd=if fatload mmc 0:1 0x80000 safety-encoder.img; then bootcircle 0x80000; fi
bootdelay=3
preboot=run circle_preboot
U-Boot> printenv ipaddr serverip ethact
ipaddr=192.168.2.48
serverip=192.168.2.44
ethact=eth1
U-Boot> fatls mmc 0:1 /
            overlays/
    32539   bcm2710-rpi-2-b.dtb
     ...
   898336   u-boot.bin
     ...
    79686   bcm2712-rpi-cm5-cm5io.dtb
     ...
      784   config.txt
    16384   uboot.env
     ...
  1153016   kernel_2712.img
     ...
   737056   k.img
            doom/
   359160   safety-encoder.img
   359112   safety-encoder.prev

63 file(s), 3 dir(s)
```

The `fatls` listing contains other projects' files (`k.img`, `doom/`,
`kernel_2712.img` and more). They're not yours: never delete or overwrite
them. This project only ever touches `safety-encoder.*` files.

## If not

- **The countdown ends before you press a key** -> the terminal didn't have
  focus, or you typed into `tail -f` instead of `serialmon.py` ->
  power-cycle and try again.
- **`bootcmd=run circle_boot_tftp`** instead of the line above -> the board's
  eMMC autoboot switch has been reverted (L6) -> nothing is wrong. It boots
  over the network instead, which only changes L6.
- **You typed `reset`** -> the board hangs -> power-cycle it.

## Safety note

Treat the boot settings as **configuration under version control**. This
repo keeps a copy of them before and after every change, in
[docs/board/](../board/), so any change can be checked (`emmc_switch.py
--check`) and undone. A safety device whose boot path changes without a
record is not one you can trust. That's why this lesson is read-only.

## Check yourself

1. What would the board do at power-on if `bootdelay` were `0` and the eMMC
   had no `safety-encoder.img`?
2. Why does `tftp` fail at the prompt on this board until you type
   `usb start` (L3)?

<details><summary>Answers</summary>

1. It would skip the countdown and run `bootcmd`. The `fatload` fails, so the
   `if` skips `bootcircle`, and U-Boot stops at its prompt.
2. TFTP uses the USB Ethernet adapter (`ethact=eth1`). USB is only started in
   `preboot` while `web_enable=1`, and it's `0`, so the adapter doesn't
   exist yet.

</details>
