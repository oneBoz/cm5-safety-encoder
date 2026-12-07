# L6: Make it permanent (the eMMC)

[← L5](L5-ethernet.md) · **L6** · [L7 →](L7-the-safety-device.md)

## Goal

Put an image on the board's eMMC so that it boots **with no cable plugged in**,
safely: checked before it's written, with the previous image kept, and one
command to go back.

## You need

- L1–L3. The safety firmware built with `scripts/deploy.sh`, which leaves it
  in `../tftpboot/k.img`.
- `serialmon.py` and any `tftpd.py` **stopped**: the flash tool needs the
  probe and UDP port 69 for itself.

## Concept

In L3 you typed three U-Boot commands by hand, and nothing was checked. To
write to the eMMC, `tools/host/flash.py` types the U-Boot commands for you,
and checks every step:

```
 Mac (flash.py)                          CM5 (U-Boot, driven over the UART)
 ---------------                         ----------------------------------
 SHA-256 of the image  (release only)
 serve ONLY this file over TFTP
 "power-cycle now"  ------------------>  countdown -> key -> U-Boot>
                                         usb start
                                         tftp 0x1000000 flash-<crc>.img
 compare size + CRC-32  <--------------  crc32 0x1000000 <size>
                                         fatwrite ... safety-encoder.new
 compare CRC-32 again   <--------------  fatload + crc32  (read back)
                                         mv safety-encoder.img  -> .prev
                                         mv safety-encoder.new  -> .img
                                         fatload + bootcircle   (boot it)
 wait for build ID + "TRIP power-up"  <-  the new program's log
```

The eMMC's FAT partition then holds three of this project's files:

| File | Meaning |
|---|---|
| `safety-encoder.img` | what `bootcmd` boots |
| `safety-encoder.prev` | the image before it, for `--rollback` |
| `safety-encoder.new` | only exists while a flash runs. A leftover one means a flash was interrupted |

`flash.py` only touches these `safety-encoder.*` names, and only sends a fixed
list of commands. Never `setenv`, `saveenv` or `reset`.

Booting from the eMMC also needs `bootcmd` to point there. That is the
**eMMC switch** (`tools/host/emmc_switch.py`), a one-time change to two
settings: `bootcmd`, and `web_enable=0`. On this board it was done on
2026-12-07, and you can check it in L2 (`printenv bootcmd`).

## Do it

1. Stop `serialmon.py` (Ctrl-C) and any `tftpd.py`.
2. Flash the firmware you built:

   ```sh
   tools/.venv/bin/python tools/host/flash.py --image ../tftpboot/k.img --build-id SE-0.1.0
   ```

   Power-cycle the CM5 when it asks.
3. Restart `serialmon.py` and power-cycle again **with the Ethernet cable
   unplugged**. The board boots by itself.
4. Go back to the previous image, then forward again:

   ```sh
   tools/.venv/bin/python tools/host/flash.py --rollback      # .img <-> .prev
   tools/.venv/bin/python tools/host/flash.py --rollback      # and back
   ```

### Only for a board that still boots over TFTP: the switch

> **The board is shared.** The switch changes what boots for *every* project
> on it. Agree with its other users first. Then follow
> [setup-mac.md §10](../setup-mac.md#10-maintenance). The script records the
> settings before and after in `docs/board/` (it refuses while an old record
> is there), and `emmc_switch.py --check` / `--revert` check or undo it.

## You should see

From `flash.py` (recorded on 2026-12-07):

```
flash SE-0.1.0:

>>> Power-cycle the CM5 now (switch it off, then on). Waiting for U-Boot...

  - at the U-Boot prompt
  - TFTP flash-a12c4404.img into RAM at 0x1000000
15:54:24 192.168.2.48 RRQ flash-a12c4404.img (359160 bytes, blksize 1468)
15:54:24 192.168.2.48 sent flash-a12c4404.img in 0.07s (5.42 MB/s)
  - write safety-encoder.new and read it back
  - rename: safety-encoder.img -> safety-encoder.prev, safety-encoder.new -> safety-encoder.img
  - boot it from the eMMC
  - the board runs SE-0.1.0 and is tripped (power-up); it needs ack to run

DONE: the board runs SE-0.1.0. Restart the serial monitor, then check and ack.
```

From each `flash.py --rollback` (recorded on 2026-12-07). The first one
booted the older build (`built Dec  4 2026 01:12:36` in the serial log), and
the second one swapped back:

```
rollback:

>>> Power-cycle the CM5 now (switch it off, then on). Waiting for U-Boot...

  - at the U-Boot prompt
  - swap safety-encoder.img and safety-encoder.prev
  - boot it from the eMMC
  - the board runs SE-0.1.0 and is tripped (power-up); it needs ack to run

DONE: the board runs SE-0.1.0. Restart the serial monitor, then check and ack.
```

Both builds report the same build ID (`SE-0.1.0`). To tell them apart, read
the `built <date>` line in the serial log. A real release gets a new
`BUILD_ID` ([setup-mac.md §10](../setup-mac.md#10-maintenance)).

And on the cable-free power-up, U-Boot loads the image from the eMMC, with no
`Filename` or TFTP lines. Recorded on 2026-12-07; the byte count is your
image's size:

```
Hit any key to stop autoboot:  0
359112 bytes read in 11 ms (31.1 MiB/s)
...
Starting Circle at 0x80000 (DTB 0x2efec100)
```

## If not

Any `STOP at <step>` means **the image already on the board is unchanged**,
unless the step is the rename or the boot. The message names the step.

- **`STOP at TFTP transfer`, `rc=1` and no output** -> USB wasn't started.
  `flash.py` now runs `usb start` itself; if you see this, your copy is older
  -> update the repo.
- **`STOP at TFTP transfer`, `Rx: failed to receive: -5`** -> cable in the
  RJ45 -> move it to the Realtek adapter (L3).
- **`port busy`** -> `serialmon.py`, `screen` or `tftpd.py` is still running ->
  stop it.
- **`Filename '...'` lines at power-up** -> the board boots over TFTP: the
  switch isn't done, or was reverted -> `emmc_switch.py --check`.

## Safety note

**Never boot an image you didn't check.** `flash.py` checks the release's
SHA-256 before it touches the board, and the CRC-32 in RAM, and the CRC-32
again after reading back from the eMMC. It renames only after every check has
passed, and it keeps the previous image. A half-done flash leaves the old,
working image in place. Booting only from the eMMC also means nothing on the
cable can take over the machine (L3's safety note).

## Check yourself

1. The power fails after `fatwrite` but before the rename. What boots next?
2. Why does `flash.py` load to `0x1000000` and not straight to `0x80000`?

<details><summary>Answers</summary>

1. The old `safety-encoder.img`: it hasn't been touched yet. The leftover
   `safety-encoder.new` is reported and replaced by the next flash.
2. So nothing unchecked ever sits where it could be started. The image is
   only checked in RAM at `0x1000000`; what boots is loaded fresh from the
   eMMC, after the read-back matched.

</details>
