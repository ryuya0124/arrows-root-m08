package com.ryuya.arrowsroot;

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.system.Os;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.concurrent.TimeUnit;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/** 通常のアプリの UID ではなく Shizuku の shell ユーザーで実行する。 */
public class UserService extends IUserService.Stub {
    private static final String RELEASE = "6.1.157-android14-11-g14047afecd8b-ab16012876";
    private static final String FINGERPRINT = "FCNT/M08/fuji:16/W1VH36H.80-34-2-2-1-12-4/561d40-7d46d8:user/release-keys";
    private static final String PATCH = "2026-11-01";
    private static final String DIR = "/data/local/tmp/arrowsroot-m08";
    private static final String KO_PATH = "/data/local/tmp/kernelsu.ko";
    private static final String[] ASSETS = {"timer", "m08_ko_patch", "syms.txt",
            "kernelsu-ksu-original.ko", "kernelsu-next-original.ko", "ksud-ksu",
            "ksud-next", "susfs-guard-original.ko", "disable_modules.sh",
            "kernelsu-next7-original.ko", "ksud-next7", "m08_manager_select"};
    private static final String[] HASHES = {
            "e90f50fea171318cae1c82f3d99aabd493df66527e91d6e8fa08b2c5919641a6",
            "ba1e62c97e5929cd73d84184cec7af88cd45990a28b25cf03ff5774dcc982cdd",
            "2bc5e2b557cbcaf54abfa23fe715a46f0ac80425e2766841b7865fe9636053f7",
            "47bca54a1312e160545e526aad6a76fe0f8e6748cc155cbdcae0344a22d4c10d",
            "961d2ef0e135a71d2620f10ebdc6932ff5b43069c5cf7da595fba5ab666c4b72",
            "6f8bea8ebd31517fa78b0f49855d2eec1505d4bc9891fc1e565d760a3d12833c",
            "2771a2ae989b522b5d70f3288ad5a2f379488962d09c1fe11e13a745eba89362",
            "60fe42d586268a48b10718e1fa08664889e2ffc4099b37adbd57be3572ac16d3",
            "0a614c26720396b7825e7d1aa3edc3bb7b1c63e2285b236d967cad6c0a1033a2",
            "94b076b23b3412b17d4f87fba9e4ce912cc313033c1c355def505e22cebaac0c",
            "8b758c62cfb66a6767357b1cca77edd9ec325daa47a824de9b82b231cf7867a7",
            "e2eb2524ab6b4b509199a2d5f52969ea3ae7c1e24062ba47da9dc93456a41899"
    };
    private static final Pattern SLIDE = Pattern.compile("full_slide=(0x[0-9a-fA-F]+)");
    private static final Pattern MANAGER_APPID = Pattern.compile("MANAGER_APPID=([0-9]+)");
    private final StringBuilder log = new StringBuilder();
    private volatile String state = "IDLE";
    private volatile String warningBootId;
    private volatile boolean warningDisableModules;
    private volatile String warningVariant;
    private volatile boolean warningSusfs;
    private volatile boolean warningSpoofedManager;
    private final PackageManager packageManager;

    public UserService() { packageManager = null; }
    public UserService(Context context) { packageManager = context.getPackageManager(); }

    @Override public void destroy() { System.exit(0); }
    @Override public void exit() { destroy(); }

    @Override public synchronized String start(String apkPath, boolean disableModules,
                                               boolean ignoreDeviceWarning, String variant,
                                               boolean enableSusfs, boolean spoofedManager) {
        if (!"ksu".equals(variant) && !"next".equals(variant)
                && !"next7".equals(variant)) return "invalid root variant";
        if (state.equals("RUNNING")) return "already running";
        if (state.equals("SUCCESS")) return "already succeeded";
        if (state.equals("FAILED")) return "one attempt already made in this service";
        if (state.equals("WARNING")) {
            if (!ignoreDeviceWarning) return "device warning awaits confirmation";
            if (disableModules != warningDisableModules || enableSusfs != warningSusfs
                    || spoofedManager != warningSpoofedManager
                    || !variant.equals(warningVariant))
                return "root mode changed; cancel warning first";
        } else if (ignoreDeviceWarning) {
            return "no device warning to override";
        }
        if (packageManager == null) return "manager_check_failed|service context unavailable";
        try {
            ManagerInfo selectedManager = managerForVariant(variant);
            ManagerDiscovery.Result installed = spoofedManager
                    ? ManagerDiscovery.findSpoofed(packageManager, selectedManager)
                    : ManagerDiscovery.findStandard(packageManager, selectedManager);
            if (!installed.found) return "manager_absent";
            if (!installed.ready) return "manager_wrong_version|" + installed.versionName
                    + "|" + installed.versionCode;
        } catch (Exception e) {
            return "manager_check_failed|" + e.getMessage();
        }
        state = "RUNNING";
        log.setLength(0);
        new Thread(() -> pipeline(apkPath, disableModules, ignoreDeviceWarning,
                variant, enableSusfs, spoofedManager),
                "m08-root-pipeline").start();
        return "started";
    }

    @Override public synchronized void cancelWarning() {
        if (!state.equals("WARNING")) return;
        warningBootId = null;
        state = "IDLE";
        log.setLength(0);
    }

    @Override public synchronized String status() {
        return "STATE=" + state + "\n" + log;
    }

    @Override public String info() {
        try {
            String selinux = run(8, "getenforce").output.trim();
            boolean rootActive = hasKsuRoot();
            if (rootActive && "Enforcing".equals(selinux)) observeActiveRoot();
            return "uid=" + Os.getuid() + "\n" +
                    "kernel=" + run(8, "uname", "-r").output.trim() + "\n" +
                    "fingerprint=" + run(8, "getprop", "ro.build.fingerprint").output.trim() + "\n" +
                    "patch=" + run(8, "getprop", "ro.build.version.security_patch").output.trim() + "\n" +
                    "selinux=" + selinux + "\n" +
                    "root=" + (rootActive ? "active" : "absent") + "\n" +
                    "active_manager=" + (rootActive ? activeManagerChoice() : "none") + "\n" +
                    "ksu_manager=" + managerStatus(ManagerInfo.KSU) + "\n" +
                    "ksun_manager=" + managerStatus(ManagerInfo.NEXT) + "\n" +
                    "ksun7_manager=" + managerStatus(ManagerInfo.NEXT7) + "\n" +
                    "ksun_spoofed_manager=" + spoofedManagerStatus(ManagerInfo.NEXT) + "\n" +
                    "ksun7_spoofed_manager=" + spoofedManagerStatus(ManagerInfo.NEXT7) + "\n" +
                    "ksun_standard_code=" + standardNextCode() + "\n" +
                    "susfs=" + (hasSusfsGuard() ? "active" : "absent");
        } catch (Exception e) { return "info error: " + e; }
    }

    private synchronized void observeActiveRoot() {
        if (!state.equals("IDLE")) return;
        append("KernelSU root already active on this boot");
        state = "SUCCESS";
    }

    private String managerStatus(ManagerInfo manager) {
        try {
            if (packageManager == null) return "absent";
            ManagerDiscovery.Result installed = ManagerDiscovery.find(packageManager, manager);
            if (installed.ready) return manager != ManagerInfo.KSU
                    && !manager.packageName.equals(installed.packageName)
                    ? "spoofed:" + manager.displayVersion() : manager.displayVersion();
            return installed.found ? ManagerInfo.MISMATCH : "absent";
        } catch (Exception ignored) {
            // 一方の照会に失敗しても他の端末情報は表示する。
        }
        return "absent";
    }

    private String spoofedManagerStatus(ManagerInfo manager) {
        try {
            if (packageManager != null &&
                    ManagerDiscovery.findSpoofed(packageManager, manager).ready)
                return "spoofed:" + manager.displayVersion();
        } catch (Exception ignored) {
            // A separate Manager query must not hide the rest of device info.
        }
        return "absent";
    }

    private String standardNextCode() {
        if (packageManager == null) return "absent";
        ManagerDiscovery.Result standard = ManagerDiscovery.findStandard(packageManager,
                ManagerInfo.NEXT7);
        return standard.found ? Long.toString(standard.versionCode) : "absent";
    }

    private String activeManagerChoice() {
        try {
            if (packageManager == null || !new File(DIR, "m08_manager_select").canExecute())
                return "unknown";
            Result state = run(8, "su", "-c", DIR + "/m08_manager_select get");
            Matcher match = MANAGER_APPID.matcher(state.output);
            if (state.exit != 0 || !match.find()) return "unknown";
            int appId = Integer.parseInt(match.group(1));
            ManagerDiscovery.Result standard = ManagerDiscovery.findStandard(packageManager,
                    ManagerInfo.NEXT7);
            if (standard.found && appId == managerAppId(standard.packageName))
                return standard.versionCode == 33355 ? "next" : "next7";
            ManagerDiscovery.Result spoofed5 = ManagerDiscovery.findSpoofed(packageManager,
                    ManagerInfo.NEXT);
            if (spoofed5.ready && appId == managerAppId(spoofed5.packageName))
                return "next_spoofed";
            ManagerDiscovery.Result spoofed7 = ManagerDiscovery.findSpoofed(packageManager,
                    ManagerInfo.NEXT7);
            if (spoofed7.ready && appId == managerAppId(spoofed7.packageName))
                return "next7_spoofed";
        } catch (Exception ignored) {
            // Existing root may use another KernelSU build without this helper.
        }
        return "unknown";
    }

    private int managerAppId(String packageName) throws PackageManager.NameNotFoundException {
        return packageManager.getApplicationInfo(packageName,
                PackageManager.ApplicationInfoFlags.of(0)).uid % 100_000;
    }

    private static ManagerInfo managerForVariant(String variant) {
        if ("next7".equals(variant)) return ManagerInfo.NEXT7;
        return "next".equals(variant) ? ManagerInfo.NEXT : ManagerInfo.KSU;
    }

    private void pipeline(String apkPath, boolean disableModules, boolean ignoreDeviceWarning,
                          String variant, boolean enableSusfs, boolean spoofedManager) {
        try {
            append("M08 preflight");
            require(Os.getuid() == 2000, "Shizuku must run as ADB shell (uid 2000)");
            requireValue("uname", RELEASE, "uname", "-r");
            requireValue("bootloader lock", "1", "getprop", "ro.boot.flash.locked");
            requireValue("SELinux", "Enforcing", "getenforce");
            if (hasKsuRoot()) {
                append("KernelSU already active; keeping current root untouched");
                state = "SUCCESS";
                return;
            }
            String bootId = readFile("/proc/sys/kernel/random/boot_id").trim();
            require(bootId.matches("[0-9a-f-]{36}"), "cannot read boot ID");
            if (ignoreDeviceWarning)
                require(bootId.equals(warningBootId), "boot changed since warning; cancel and recheck");
            Result fingerprint = run(12, "getprop", "ro.build.fingerprint");
            Result patchLevel = run(12, "getprop", "ro.build.version.security_patch");
            require(fingerprint.exit == 0 && patchLevel.exit == 0, "cannot read device identity");
            String actualFingerprint = fingerprint.output.trim();
            String actualPatch = patchLevel.output.trim();
            if (!FINGERPRINT.equals(actualFingerprint) || !PATCH.equals(actualPatch)) {
                if (!ignoreDeviceWarning) {
                    warningBootId = bootId;
                    warningDisableModules = disableModules;
                    warningVariant = variant;
                    warningSusfs = enableSusfs;
                    warningSpoofedManager = spoofedManager;
                    append("WARNING: device identity differs from tested M08");
                    append("fingerprint=" + actualFingerprint);
                    append("security patch=" + actualPatch);
                    append("Expected fingerprint=" + FINGERPRINT + ", patch=" + PATCH);
                    append("MODULE_MODE=" + (disableModules ? "disabled" : "normal"));
                    append("ROOT_VARIANT=" + variant + " SUSFS=" + enableSusfs
                            + " SPOOFED_MANAGER=" + spoofedManager);
                    append("Native kernel checks remain mandatory; incorrect hardware may crash or reboot");
                    state = "WARNING";
                    return;
                }
                append("Device identity warning explicitly overridden for this boot");
            }
            ManagerInfo selectedManager = managerForVariant(variant);
            require(packageManager != null, "manager service context unavailable");
            ManagerDiscovery.Result installedManager =
                    spoofedManager ? ManagerDiscovery.findSpoofed(packageManager, selectedManager)
                            : ManagerDiscovery.findStandard(packageManager, selectedManager);
            require(installedManager.ready,
                    selectedManager.displayVersion() + " required; found "
                            + (installedManager.found ? installedManager.versionName : "absent"));
            String managerPackage = installedManager.packageName;
            append("Manager: " + managerPackage + " " + installedManager.versionName);
            int managerAppId = 0;
            if (!"ksu".equals(variant)) {
                managerAppId = managerAppId(managerPackage);
                require(managerAppId >= 10_000 && managerAppId <= 19_999,
                        "invalid selected Manager app ID: " + managerAppId);
            }

            File dir = new File(DIR);
            require(dir.isDirectory() || dir.mkdirs(), "cannot create staging directory");
            try (ZipFile apk = new ZipFile(apkPath)) {
                for (int i = 0; i < ASSETS.length; i++) stage(apk, ASSETS[i], HASHES[i]);
            }
            Result build = run(15, DIR + "/timer", "build");
            require(build.exit == 0 && build.output.contains(RELEASE), "timer build profile failed: " + build.output);
            File marker = new File(DIR, "attempt.boot");
            if (marker.exists()) require(!readFile(marker.getPath()).trim().equals(bootId),
                    "this boot was already attempted; inspect logs before another attempt");
            writeFile(marker, bootId + "\n");

            // The fixed path is required by timer.c. Discard any module left by an older boot.
            File fixedKo = new File(KO_PATH);
            require(!fixedKo.exists() || fixedKo.delete(), "cannot remove old patched KO");

            append("Measuring this boot's KASLR slide");
            Result leak = run(150, DIR + "/timer", "leak");
            append(leak.output);
            require(leak.exit == 0 && leak.output.contains("leak-only run complete"), "slide probe failed");
            Matcher match = SLIDE.matcher(leak.output);
            require(match.find(), "full KASLR slide missing");
            long slide = Long.parseUnsignedLong(match.group(1).substring(2), 16);
            require(slide != 0 && slide < (1L << 39) && (slide & 0x1fffffL) == 0,
                    "invalid KASLR slide");
            append("slide=" + match.group(1) + " (this boot only)");

            String patched = DIR + "/kernelsu-patched.ko";
            File oldPatched = new File(patched);
            require(!oldPatched.exists() || oldPatched.delete(), "cannot remove old staged KO");
            Result patch = run(30, DIR + "/m08_ko_patch", DIR + "/kernelsu-"
                            + variant + "-original.ko",
                    patched, DIR + "/syms.txt", match.group(1), RELEASE);
            append(patch.output);
            require(patch.exit == 0 && patch.output.contains("TRACK_THRONE=patched")
                    && patch.output.contains("NOENFORCE=patched")
                    && patch.output.contains("PATCHED=" + ("next".equals(variant) ? 229
                    : "next7".equals(variant) ? 247 : 244)
                    + " MISSING=0"), "KernelSU patch incomplete");
            Result check = run(15, DIR + "/timer", "checkko", patched, match.group(1));
            require(check.exit == 0 && check.output.contains("[checkko] match"),
                    "patched KO does not match this boot: " + check.output);
            copyFile(new File(patched), fixedKo);
            check = run(15, DIR + "/timer", "checkko", KO_PATH, match.group(1));
            require(check.exit == 0 && check.output.contains("[checkko] match"),
                    "final KO did not pass address validation");

            String guardPatched = DIR + "/susfs-guard-patched.ko";
            if (enableSusfs) {
                require(!new File(guardPatched).exists() || new File(guardPatched).delete(),
                        "cannot remove old SuSFS Guard KO");
                Result guard = run(30, DIR + "/m08_ko_patch",
                        DIR + "/susfs-guard-original.ko", guardPatched,
                        DIR + "/syms.txt", match.group(1), RELEASE);
                append(guard.output);
                require(guard.exit == 0 && guard.output.contains("PATCHED=97 MISSING=0"),
                        "SuSFS Guard patch incomplete");
                Result guardCheck = run(15, DIR + "/timer", "checkko", guardPatched,
                        match.group(1));
                require(guardCheck.exit == 0 && guardCheck.output.contains("[checkko] match"),
                        "SuSFS Guard KO failed address validation");
            }

            append("Loading KernelSU LKM (one attempt)");
            Result load = run(150, DIR + "/timer", "capload",
                    Integer.toString(managerAppId));
            append(load.output);
            require(load.exit == 0 && load.output.contains("report=1 load_ret=0")
                    && load.output.contains("enforce=1"), "capload failed; do not retry automatically");
            if (!"ksu".equals(variant))
                require(load.output.contains("MANAGER_APPID=" + managerAppId),
                        "loaded, but selected Manager app ID was not verified");
            require(fixedKo.delete(), "loaded, but could not remove boot-specific KO");
            oldPatched.delete();
            String ksud = DIR + "/ksud-" + variant;
            append("Selected Manager app ID " + managerAppId + " for " + managerPackage);
            require(hasKsuRoot(ksud), "KernelSU LKM loaded, but its root shell is unavailable");
            if (enableSusfs) {
                append("Loading SuSFS Guard LKM");
                Result guardLoad = runRoot(ksud, 45, ksud + " insmod " + guardPatched);
                append(guardLoad.output);
                require(guardLoad.exit == 0 && hasSusfsGuard(ksud),
                        "SuSFS Guard did not load");
                require(new File(guardPatched).delete(), "cannot remove boot-specific SuSFS KO");
            }

            if (disableModules) {
                append("Disabling all KernelSU modules before late-load");
                Result disabled = runRoot(ksud, 30, "sh " + DIR + "/disable_modules.sh mark");
                require(disabled.exit == 0 && disabled.output.contains("MODULES_DISABLED="),
                        "module disable failed; late-load was not started: " + disabled.output);
                append(disabled.output);
            }

            append("Starting KernelSU userspace");
            Result late = runRoot(ksud, 90, ksud + " late-load --allow-shell"
                    + (!"ksu".equals(variant) ? " --package-name " + managerPackage : ""));
            append(late.output);
            require(late.exit == 0, "ksud late-load failed");
            if (!"ksu".equals(variant)
                    && !ManagerInfo.NEXT.packageName.equals(managerPackage)) {
                // v3.4.2 ksud restarts the requested package, but its Activity class is
                // hard-coded to the standard build. Resolve the spoofed build's launcher.
                Intent launcher = packageManager.getLaunchIntentForPackage(managerPackage);
                if (launcher != null && launcher.getComponent() != null) {
                    Result launch = run(12, "am", "start", "-n",
                            launcher.getComponent().flattenToString());
                    append("Spoofed Manager launch: " + launch.output.trim());
                } else {
                    append("Spoofed Manager launcher unavailable; open Manager manually");
                }
            }
            if (disableModules) {
                Result verify = runRoot(ksud, 15, "sh " + DIR + "/disable_modules.sh verify");
                require(verify.exit == 0 && verify.output.contains("MODULES_DISABLED="),
                        "module disable markers changed during late-load: " + verify.output);
                append("Verified " + verify.output.trim());
            }
            require(hasKsuRoot(ksud), "KernelSU root shell did not return uid 0");
            requireValue("SELinux after load", "Enforcing", "getenforce");
            append("SUCCESS: " + managerPackage + " uid 0, SELinux Enforcing"
                    + (enableSusfs ? ", SuSFS Guard loaded" : "") + "; root lasts until reboot");
            state = "SUCCESS";
        } catch (Exception e) {
            append("FAILED: " + e.getMessage());
            state = "FAILED";
        }
    }

    private boolean hasKsuRoot() {
        try {
            Result result = run(15, "su", "-c", "id");
            if (result.exit == 0 && result.output.contains("uid=0(root)")
                    && result.output.contains("u:r:ksu:s0")) return true;
        } catch (Exception ignored) { }
        for (String variant : new String[] {"next7", "next", "ksu"}) {
            String ksud = DIR + "/ksud-" + variant;
            if (new File(ksud).exists() && hasKsuRoot(ksud)) return true;
        }
        return false;
    }

    private boolean hasKsuRoot(String ksud) {
        try {
            Result result = runRoot(ksud, 15, "id");
            return result.exit == 0 && result.output.contains("uid=0(root)")
                    && result.output.contains("u:r:ksu:s0");
        } catch (Exception e) { return false; }
    }

    private static boolean hasSusfsGuard(String ksud) {
        try {
            // Guard hides its module directory from shell, including Shizuku's uid 2000.
            return runRoot(ksud, 8, "test -d /sys/module/susfs_guard_lkm").exit == 0;
        } catch (Exception e) { return false; }
    }

    private static boolean hasSusfsGuard() {
        try {
            if (run(8, "su", "-c", "test -d /sys/module/susfs_guard_lkm").exit == 0)
                return true;
        } catch (Exception ignored) { }
        for (String variant : new String[] {"next7", "next", "ksu"}) {
            String ksud = DIR + "/ksud-" + variant;
            if (new File(ksud).exists() && hasSusfsGuard(ksud)) return true;
        }
        return false;
    }

    private void requireValue(String label, String expected, String... command) throws Exception {
        Result result = run(12, command);
        require(result.exit == 0 && expected.equals(result.output.trim()),
                label + " mismatch: " + result.output.trim());
    }

    private static void require(boolean condition, String message) throws Exception {
        if (!condition) throw new Exception(message);
    }

    /** 開済みの APK アーカイブからアセットを展開し、SHA-256 を検証して配置する。 */
    private void stage(ZipFile apk, String asset, String expected) throws Exception {
        File out = new File(DIR, asset);
        File tmp = new File(DIR, asset + ".new");
        ZipEntry entry = apk.getEntry("assets/" + asset);
        require(entry != null, "APK missing " + asset);
        try (InputStream in = apk.getInputStream(entry);
             FileOutputStream stream = new FileOutputStream(tmp)) {
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) != -1) stream.write(buf, 0, n);
            stream.getFD().sync();
        }
        require(expected.equals(sha256(tmp)), asset + " SHA-256 mismatch");
        require(!out.exists() || out.delete(), "cannot replace " + asset);
        require(tmp.renameTo(out), "cannot publish " + asset);
        if (asset.equals("timer") || asset.equals("m08_ko_patch")
                || asset.equals("m08_manager_select") || asset.startsWith("ksud-"))
            require(out.setExecutable(true, false), "cannot execute " + asset);
        append("verified " + asset);
    }

    private static final char[] HEX_DIGITS = "0123456789abcdef".toCharArray();

    private static String sha256(File file) throws Exception {
        MessageDigest md = MessageDigest.getInstance("SHA-256");
        try (InputStream in = new FileInputStream(file)) {
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) != -1) md.update(buf, 0, n);
        }
        byte[] digest = md.digest();
        char[] hex = new char[digest.length * 2];
        for (int i = 0; i < digest.length; i++) {
            int value = digest[i] & 0xff;
            hex[i * 2] = HEX_DIGITS[value >>> 4];
            hex[i * 2 + 1] = HEX_DIGITS[value & 0x0f];
        }
        return new String(hex);
    }

    private static String readFile(String path) throws Exception {
        try (FileInputStream in = new FileInputStream(path)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[512];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
            return out.toString(StandardCharsets.UTF_8);
        }
    }

    private static void writeFile(File file, String data) throws Exception {
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(data.getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        }
    }

    private static void copyFile(File from, File to) throws Exception {
        try (FileInputStream in = new FileInputStream(from);
             FileOutputStream out = new FileOutputStream(to)) {
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
            out.getFD().sync();
        }
        require(from.length() == to.length() && sha256(from).equals(sha256(to)),
                "KO copy verification failed");
    }

    private static Result runRoot(String ksud, int seconds, String command) throws Exception {
        if (!ksud.endsWith("/ksud-next7"))
            return run(seconds, "su", "-c", command);
        Result raw = runWithInput(seconds,
                command + "\nrc=$?\necho __M08_ROOT_RC__=$rc\nexit\n",
                ksud, "debug", "su");
        Matcher match = Pattern.compile("__M08_ROOT_RC__=([0-9]+)").matcher(raw.output);
        int exit = -1;
        while (match.find()) exit = Integer.parseInt(match.group(1));
        return new Result(raw.exit == 0 ? exit : raw.exit, raw.output);
    }

    private static Result run(int seconds, String... command) throws Exception {
        return runWithInput(seconds, null, command);
    }

    private static Result runWithInput(int seconds, String input, String... command) throws Exception {
        Process process = new ProcessBuilder(command).redirectErrorStream(true).start();
        if (input != null) process.getOutputStream().write(input.getBytes(StandardCharsets.UTF_8));
        process.getOutputStream().close();
        ByteArrayOutputStream output = new ByteArrayOutputStream();
        Thread reader = new Thread(() -> {
            try (InputStream in = process.getInputStream()) {
                byte[] buf = new byte[4096];
                int n;
                while ((n = in.read(buf)) != -1) {
                    synchronized (output) {
                        if (output.size() < 200000) output.write(buf, 0, n);
                    }
                }
            } catch (IOException ignored) { }
        }, "m08-output-reader");
        reader.setDaemon(true);
        reader.start();
        if (!process.waitFor(seconds, TimeUnit.SECONDS))
            throw new IOException(Arrays.toString(command) + " timed out; process left running for inspection");
        reader.join(2000);
        synchronized (output) {
            return new Result(process.exitValue(), output.toString(StandardCharsets.UTF_8));
        }
    }

    private synchronized void append(String line) {
        log.append(line.trim()).append('\n');
        if (log.length() > 100000) log.delete(0, log.length() - 100000);
    }

    private static final class Result {
        final int exit;
        final String output;
        Result(int exit, String output) { this.exit = exit; this.output = output; }
    }
}
