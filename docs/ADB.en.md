# ADB without Shizuku

[README](../README.en.md) / [日本語](ADB.md)

Use the app's bundled tools from a PC's ADB shell (uid 2000). This does not unlock the bootloader or modify the boot image. A failed `run` attempt may reboot the device. Do not retry during the same boot. If root is already active, the script makes no changes.

1. Extract the source bundle ZIP from [Releases](https://github.com/ryuya0124/arrows-root-m08/releases) and open the `arrows-root-m08` directory.
2. Install [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2) or [KernelSU Next Manager v3.4.2](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2).
3. Authorize USB or Wireless debugging and specify the M08 serial.

```sh
adb devices
SERIAL='your M08 serial'
adb -s "$SERIAL" shell id
adb -s "$SERIAL" shell 'mkdir -p /data/local/tmp/arrowsroot-m08'
adb -s "$SERIAL" push app/src/main/assets/. /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-assets.sha256 scripts/adb-root-device.sh /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" shell 'chmod 700 /data/local/tmp/arrowsroot-m08 && chmod 700 /data/local/tmp/arrowsroot-m08/timer /data/local/tmp/arrowsroot-m08/m08_ko_patch /data/local/tmp/arrowsroot-m08/ksud-ksu /data/local/tmp/arrowsroot-m08/ksud-next /data/local/tmp/arrowsroot-m08/ksud-next7'
```

Confirm `id` reports `uid=2000(shell)`. To check Manager detection alone, use the command below. The script recognizes both the standard and official spoofed KernelSU Next builds. For spoofed builds, it checks the version and the signing certificate SHA-256 with the bundled `ksud-next`.

```sh
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh manager --next'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh manager --next7'
```

Use one matching command pair below. Run `run` only if `check` reports `Preflight passed`. `--susfs` also loads SuSFS Guard.

```sh
# KernelSU
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --susfs'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --susfs'

# KernelSU Next UAPI 5
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --next --susfs'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --next --susfs'

# KernelSU Next UAPI 7
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --next7 --susfs'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --next7 --susfs'
```

Remove `--susfs` from both commands if you do not need it. Add `--disable-modules` to `run` to disable all modules before startup. After reviewing a fingerprint or security patch mismatch, add `--ignore-device-warning` to both `check` and `run` to proceed. The kernel, locked bootloader, and SELinux checks remain mandatory.

`manager` checks the Manager without starting root or checking the device profile. `check` does not start root. It checks the device, Manager, asset SHA-256 values, and the boot attempt record. The script is [`scripts/adb-root-device.sh`](../scripts/adb-root-device.sh). If it reports `KernelSU root is already active`, do not run again.
