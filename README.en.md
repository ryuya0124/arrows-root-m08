# arrows root M08

[![GitHub stars](https://img.shields.io/github/stars/ryuya0124/arrows-root-m08?style=flat-square&color=e0a500)](https://github.com/ryuya0124/arrows-root-m08/stargazers)
[![GitHub release downloads](https://img.shields.io/github/downloads/ryuya0124/arrows-root-m08/total?style=flat-square&color=007ec6)](https://github.com/ryuya0124/arrows-root-m08/releases)
[![GitHub release](https://img.shields.io/github/v/release/ryuya0124/arrows-root-m08?style=flat-square&color=2da44e)](https://github.com/ryuya0124/arrows-root-m08/releases/latest)
![Android 16](https://img.shields.io/badge/Android-16-168454?style=flat-square&logo=android&logoColor=white)

[日本語](README.md)

A temporary root app for FCNT arrows Alpha (M08). Select KernelSU v3.3.2, KernelSU Next v3.4.2 (UAPI 5), or a v3.5.0-or-newer Manager (UAPI 7). The app shows each manager's full name, UAPI, and supported version. It does not unlock the bootloader or alter the boot image. Root ends on reboot. SuSFS is installed as a separate official module.

## What it can do

- After setting up Shizuku in ADB shell mode, start temporary KernelSU or KernelSU Next root from the app. An installed compatible KernelSU Next Manager determines the initial UAPI choice.
- Install the official SuSFS LKM v2.4.0 module separately. No SuSFS KO is bundled in the app, and the official release page is linked in the UI.
- Start root with all KernelSU modules disabled using the dedicated button.
- Check the selected Manager's installation and version and the device requirements before startup, then show the current root and SuSFS status.
- Use ADB commands from a PC to attempt the same temporary root without Shizuku.

The supported M08 runs Android 16, build `W1VH36H.80-34-2-2-1-12-4`, security patch 2026-11-01, and kernel `6.1.157-android14-11-g14047afecd8b-ab16012876`. A different fingerprint or patch requires an explicit warning override. The kernel, locked bootloader, and SELinux checks remain mandatory. A failed root attempt may reboot the device.

## Use

1. Install the APK from [Releases](https://github.com/ryuya0124/arrows-root-m08/releases).
2. Install [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2), [KernelSU Next Manager v3.4.2 (UAPI 5, 33355)](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2), or [KernelSU Next Manager v3.5.0 or newer (UAPI 7, version code at least 33808)](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.5.0). Both official standard and randomized-package spoofed Next builds are supported.
3. Start [Shizuku](https://shizuku.rikka.app/guide/setup/) in ADB shell mode and grant this app permission.
4. The list shows only installed Managers with a matching supported version. A compatible KernelSU Next Manager determines the initial UAPI choice. If only KernelSU Manager is available, KernelSU is selected. Without a compatible Manager, the root buttons remain unavailable.
5. Tap **Start selected root**, or the button that disables every module before startup.

When you tap a root button, the app checks the selected Manager through Shizuku. It identifies official spoofed KernelSU Next builds by their signing certificate and matching version, regardless of their randomized package name. It shows an error and stops before startup if the Manager is missing or has the wrong version. APKs re-signed by third parties are not detected.

The selected UAPI determines both the KernelSU driver and `ksud`.

The bundled UAPI 7 driver and `ksud` remain at v3.5.0. Manager v3.5.0 or newer passes the minimum version, code, and official signer checks. A future Manager that changes its required UAPI or kernel compatibility will need a driver update in this app.

The root manager list shows only installed compatible builds, with separate choices for standard and spoofed variants. Either can be selected when both are installed. After loading the Next LKM, the app sets and verifies the kernel's Manager app ID for the selected build. Device details show each build's UAPI and version code concisely.

When root is already active, the app shows its status and leaves root and modules untouched. The SuSFS status checks for the LKM as root.

## Using SuSFS 2.4.0

1. While temporary root is active, install `susfs_guard_lkm-module-v2.4.0-r9-arm64.zip` from the [official inforcqb release](https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/v2.4.0-r9) in KernelSU Manager. The ZIP contains an `android14-6.1` KO for the M08's KMI. This app does not redistribute the ZIP or KO.
2. Use **Soft reboot** in KernelSU Next Manager to apply it. In v3.5.0 this reruns `post-fs-data`, so the official module selects and loads its KO. This app does not load SuSFS. If another Guard version is already loaded, a soft reboot retains that kernel module and the official loader avoids stacking. Reboot normally first, then start temporary root and install the new module.
3. The official module loads the LKM but does not configure hiding rules. Configure any needed rules through the [official control interface](https://github.com/inforcqb/susfs4ksu-for-lkm/blob/main/PROC_INTERFACES.en.md).

The old bundled Guard has been removed. Check the KernelSU module card and `/data/adb/modules/susfs_guard_lkm/load.log` for the actual load result. See the [upstream instructions](https://github.com/inforcqb/susfs4ksu-for-lkm).

After each full reboot, start temporary root and then use the Manager's soft reboot to run the external module's `post-fs-data`. Temporary root's `late-load` alone does not run it.

Disabling all modules creates a `disable` file in each module. They remain disabled after reboot until you reenable them individually in the Manager.

## Without Shizuku

Use the bundled tools from a PC's ADB shell. Extract the source bundle ZIP and follow the [ADB guide](docs/ADB.en.md). `manager --next` and `manager --next7` check Manager detection without starting root; `--spoofed` explicitly selects an official randomized-package build. Run `check` for the device preflight; only `run` starts a root attempt.

See the [developer documentation](docs/DEVELOPMENT.md) for build details and technical limitations. The app uses Material 3 and supports Japanese and English.

## Support development

If this project helps you, consider supporting my work on [GitHub Sponsors](https://github.com/sponsors/ryuya0124).

[![Support development](https://img.shields.io/badge/Sponsor-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/ryuya0124)
