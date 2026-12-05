# ADB without Shizuku

[README](../README.en.md) / [日本語](ADB.md)

This route uses the PC's `adb shell` (uid 2000) to run the bundled tools. It does not install or start Shizuku, and it does not use the app buttons. It uses the same `timer`, KO patcher, and KernelSU v3.3.1 payload as the app. It does not unlock the bootloader or change the boot image.

**Use only on the M08 kernel listed in the README.** `timer leak` and `timer capload` may reboot the device if they fail. Make only one attempt per boot. Do not retry after failure, disconnection, or interruption during the same boot. The device script records the boot ID in `attempt.boot` to block a repeat. If KernelSU root is already active, it makes no changes.

## Prepare

1. Extract the **source bundle ZIP** from [Releases](https://github.com/ryuya0124/arrows-root-m08/releases) and open a terminal in the extracted `arrows-root-m08` directory. These examples use a macOS/Linux/WSL shell.
2. Install [KernelSU Manager v3.3.1 (32680)](https://github.com/tiann/KernelSU/releases/tag/v3.3.1) on the device.
3. Authorize USB or Wireless debugging. Use `adb devices` to identify the **M08 serial**, especially when more than one device is connected.

```sh
adb devices
SERIAL='your M08 serial'
adb -s "$SERIAL" shell id
```

Check that `id` reports `uid=2000(shell)`. Do not run `adb root`.

## Stage files and check

```sh
adb -s "$SERIAL" shell 'mkdir -p /data/local/tmp/arrowsroot-m08'
adb -s "$SERIAL" push app/src/main/assets/. /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-assets.sha256 /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-root-device.sh /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" shell 'chmod 700 /data/local/tmp/arrowsroot-m08 && chmod 700 /data/local/tmp/arrowsroot-m08/timer /data/local/tmp/arrowsroot-m08/m08_ko_patch /data/local/tmp/arrowsroot-m08/ksud'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check'
```

`check` does not start root. It checks the shell UID, kernel, locked bootloader, SELinux, build, patch, KernelSU Manager, asset SHA-256, and whether this boot has already been attempted. If root is already active, it exits early without the remaining checks; stop when it says `KernelSU root is already active`. On an unrooted device, continue only after `Preflight passed`. Review the [device script](../scripts/adb-root-device.sh) before running it.

## Start root

After a successful check, run **one** of these commands. Shizuku is not required.

```sh
# Normal mode
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run'
```

```sh
# Disable all KernelSU modules before startup
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --disable-modules'
```

Success reports `SUCCESS: KernelSU uid 0, SELinux Enforcing`. `--disable-modules` creates a `disable` marker for each module. This persists across reboot; reenable modules individually in KernelSU Manager.

If the build fingerprint or security patch differs, `check` and `run` stop. To proceed after reviewing the mismatch, add `--ignore-device-warning` to **both** commands:

```sh
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check --ignore-device-warning'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run --ignore-device-warning'
```

Kernel, bootloader, and SELinux checks remain mandatory. Other builds have not been verified.

The ADB route itself has not been run from an unrooted device. See the [developer documentation](DEVELOPMENT.md) for technical details and app-route validation.
