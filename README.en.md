# arrows root M08

[日本語](README.md)

A temporary root app for FCNT arrows Alpha (M08). Select KernelSU v3.3.2 or KernelSU Next v3.4.2 with UAPI 5 or UAPI 7, and optionally load SuSFS Guard LKM. The app shows each manager's full name, UAPI, and supported version. It does not unlock the bootloader or alter the boot image. Root ends on reboot.

## What it can do

- After setting up Shizuku in ADB shell mode, start temporary KernelSU or KernelSU Next root from the app. An installed compatible KernelSU Next Manager determines the initial UAPI choice.
- Load SuSFS Guard LKM alongside root. It is enabled by default, and the app shows whether Guard was detected after loading.
- Start root with all KernelSU modules disabled using the dedicated button.
- Check the selected Manager's installation and version and the device requirements before startup, then show the current root and SuSFS Guard status.
- Use ADB commands from a PC to attempt the same temporary root without Shizuku.

The supported M08 runs Android 16, build `W1VH36H.80-34-2-2-1-12-4`, security patch 2026-11-01, and kernel `6.1.157-android14-11-g14047afecd8b-ab16012876`. A different fingerprint or patch requires an explicit warning override. The kernel, locked bootloader, and SELinux checks remain mandatory. A failed root attempt may reboot the device.

## Use

1. Install the APK from [Releases](https://github.com/ryuya0124/arrows-root-m08/releases).
2. Install either [KernelSU Manager v3.3.2](https://github.com/tiann/KernelSU/releases/tag/v3.3.2) or [KernelSU Next Manager v3.4.2](https://github.com/KernelSU-Next/KernelSU-Next/releases/tag/v3.4.2). Next UAPI 5 uses release build `33355`; UAPI 7 uses [official CI build](https://github.com/KernelSU-Next/KernelSU-Next/actions/runs/49091211103) `33764`. Both standard and spoofed official builds are supported.
3. Start [Shizuku](https://shizuku.rikka.app/guide/setup/) in ADB shell mode and grant this app permission.
4. The list shows only installed Managers with a matching supported version. A compatible KernelSU Next Manager determines the initial UAPI choice. If only KernelSU Manager is available, KernelSU is selected. Without a compatible Manager, the root buttons remain unavailable. SuSFS Guard is on by default.
5. Tap **Start selected root**, or the button that disables every module before startup.

When you tap a root button, the app checks the selected Manager through Shizuku. It identifies official spoofed KernelSU Next builds by their signing certificate and matching version, regardless of their randomized package name. It shows an error and stops before startup if the Manager is missing or has the wrong version. APKs re-signed by third parties are not detected.

The selected UAPI determines both the KernelSU driver and `ksud`.

The root manager list shows only installed compatible builds, with separate choices for standard and spoofed variants. Either can be selected when both are installed. After loading the Next LKM, the app sets and verifies the kernel's Manager app ID for the selected build. Device details show each build's UAPI and version code concisely.

When root is already active, the app shows its status and leaves root and modules untouched. The SuSFS status checks for Guard as root. Configure SuSFS with `ksud` or a SuSFS tool; the official KernelSU Manager has no dedicated SuSFS settings screen.

Disabling all modules creates a `disable` file in each module. They remain disabled after reboot until you reenable them individually in the Manager.

## Without Shizuku

Use the bundled tools from a PC's ADB shell. Extract the source bundle ZIP and follow the [ADB guide](docs/ADB.en.md). `manager --next` and `manager --next7` check Manager detection, including official spoofed builds, without starting root. Run `check` for the device preflight; only `run` starts a root attempt.

See the [developer documentation](docs/DEVELOPMENT.md) for build details and technical limitations. The app uses Material 3 and supports Japanese and English.

## Support development

If this project helps you, consider supporting my work on [GitHub Sponsors](https://github.com/sponsors/ryuya0124).

[![Support development](https://img.shields.io/badge/Sponsor-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/ryuya0124)
