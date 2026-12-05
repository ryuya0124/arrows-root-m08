# arrows root M08

[日本語](README.md)

This experimental app starts temporary KernelSU root on the FCNT arrows Alpha (M08). It does not unlock the bootloader or modify the boot image. Root ends when the device reboots.

Root startup has been confirmed on a matching M08. A failed attempt may reboot the device. Other devices and updated builds have not been verified.

## Supported device

| Item | Tested value |
| --- | --- |
| Model | FCNT arrows Alpha (M08) |
| Android | 16 |
| Build | `W1VH36H.80-34-2-2-1-12-4` |
| Security patch | 2026-11-01 |
| Kernel | `6.1.157-android14-11-g14047afecd8b-ab16012876` |

The app warns when the build fingerprint or security patch differs. The kernel, locked bootloader, and SELinux checks cannot be bypassed. Continuing past a device warning is untested and may crash or reboot the device.

## Setup and use

1. Install the APK from [Releases](https://github.com/ryuya0124/arrows-root-m08/releases).
2. Install [KernelSU Manager v3.3.1 (32680)](https://github.com/tiann/KernelSU/releases/tag/v3.3.1).
3. Start [Shizuku](https://shizuku.rikka.app/guide/setup/) through Wireless debugging or ADB in **shell mode**. Starting root from an unrooted device requires shell mode.
4. Open arrows root M08 and grant Shizuku permission if prompted. The app connects automatically when Shizuku starts. If KernelSU is already active, its status appears without tapping a root button.
5. On an unrooted device, tap **Start root and KernelSU**. To disable every KernelSU module before startup, tap **Start root with all modules disabled**. Confirm **KernelSU active** and `STATE=SUCCESS` after the operation.

Disabled modules stay disabled after reboot. Reenable them individually in KernelSU Manager. If KernelSU is already active, neither button changes the current module state.

After reboot, start Shizuku in shell mode again. The app supports Japanese and English based on the device or app language setting.

## ADB without Shizuku

If you do not want to use Shizuku, run the bundled tools from your PC through ADB shell. Extract the **source bundle ZIP**, specify the M08 serial, and run `check` before `run`. Neither the app buttons nor Shizuku permissions are required.

```sh
SERIAL='your M08 serial'
adb -s "$SERIAL" shell id
adb -s "$SERIAL" shell 'mkdir -p /data/local/tmp/arrowsroot-m08'
adb -s "$SERIAL" push app/src/main/assets/. /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" push scripts/adb-assets.sha256 scripts/adb-root-device.sh /data/local/tmp/arrowsroot-m08/
adb -s "$SERIAL" shell 'chmod 700 /data/local/tmp/arrowsroot-m08 && chmod 700 /data/local/tmp/arrowsroot-m08/timer /data/local/tmp/arrowsroot-m08/m08_ko_patch /data/local/tmp/arrowsroot-m08/ksud'
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh check'
```

Only if `check` reports `Preflight passed`, run:

```sh
adb -s "$SERIAL" shell 'sh /data/local/tmp/arrowsroot-m08/adb-root-device.sh run'
```

If it reports `KernelSU root is already active`, no run is needed. `id` must report `uid=2000(shell)`. `run` starts the root attempt and a failure may reboot the device. See the [ADB guide](docs/ADB.en.md) for the module-disabled and explicit device-warning override options.

## Troubleshooting

- **Shizuku does not connect:** Check that it is running. Use shell mode when starting root from an unrooted device.
- **Device information differs:** Review the execution log before choosing **Ignore warning and continue**. Required kernel and security checks remain in effect.
- **Operation failed:** Save the execution log. The app does not automatically retry during the same boot.

Root startup was verified with v0.3.0. The warning override and module-disabled startup added in v0.4.0 have not been run from an unrooted device. See the [developer documentation](docs/DEVELOPMENT.md) for details. The UI uses Material 3.
