package com.ryuya.arrowsroot;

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

/** Runs as Shizuku's shell user; never as the ordinary application UID. */
public class UserService extends IUserService.Stub {
    private static final String RELEASE = "6.1.157-android14-11-g14047afecd8b-ab16012876";
    private static final String FINGERPRINT = "FCNT/M08/fuji:16/W1VH36H.80-34-2-2-1-12-4/561d40-7d46d8:user/release-keys";
    private static final String PATCH = "2026-11-01";
    private static final String DIR = "/data/local/tmp/arrowsroot-m08";
    private static final String KO_PATH = "/data/local/tmp/kernelsu.ko";
    private static final String[] ASSETS = {"timer", "m08_ko_patch", "syms.txt",
            "kernelsu-original.ko", "ksud", "disable_modules.sh"};
    private static final String[] HASHES = {
            "bcd6a0115e21a612c07cc2e99a010c88e46073545c94860d632cfc570e53b283",
            "ba1e62c97e5929cd73d84184cec7af88cd45990a28b25cf03ff5774dcc982cdd",
            "6ca7d54a83661d5f975620605bda57435a170b1b17a6130f021ca578b2f7ce08",
            "27d45be86a68e03aa9d8e103fe229c66245f5c3ddccd236e52272131ad156f0e",
            "049491e2b4cc0a6c913d3920cb90b8c94c9e8ca96c0ee92818293304973bfb1b",
            "0a614c26720396b7825e7d1aa3edc3bb7b1c63e2285b236d967cad6c0a1033a2"
    };
    private static final Pattern SLIDE = Pattern.compile("full_slide=(0x[0-9a-fA-F]+)");
    private final StringBuilder log = new StringBuilder();
    private volatile String state = "IDLE";
    private volatile String warningBootId;
    private volatile boolean warningDisableModules;

    public UserService() { }
    public UserService(android.content.Context context) { }

    @Override public void destroy() { System.exit(0); }
    @Override public void exit() { destroy(); }

    @Override public synchronized String start(String apkPath, boolean disableModules,
                                               boolean ignoreDeviceWarning) {
        if (state.equals("RUNNING")) return "already running";
        if (state.equals("SUCCESS")) return "already succeeded";
        if (state.equals("FAILED")) return "one attempt already made in this service";
        if (state.equals("WARNING")) {
            if (!ignoreDeviceWarning) return "device warning awaits confirmation";
            if (disableModules != warningDisableModules) return "root mode changed; cancel warning first";
        } else if (ignoreDeviceWarning) {
            return "no device warning to override";
        }
        state = "RUNNING";
        log.setLength(0);
        new Thread(() -> pipeline(apkPath, disableModules, ignoreDeviceWarning),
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
            return "uid=" + Os.getuid() + "\n" +
                    "kernel=" + run(8, "uname", "-r").output.trim() + "\n" +
                    "fingerprint=" + run(8, "getprop", "ro.build.fingerprint").output.trim() + "\n" +
                    "patch=" + run(8, "getprop", "ro.build.version.security_patch").output.trim() + "\n" +
                    "selinux=" + run(8, "getenforce").output.trim() + "\n" +
                    "root=" + (hasKsuRoot() ? "active" : "absent");
        } catch (Exception e) { return "info error: " + e; }
    }

    private void pipeline(String apkPath, boolean disableModules, boolean ignoreDeviceWarning) {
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
                    append("WARNING: device identity differs from tested M08");
                    append("fingerprint=" + actualFingerprint);
                    append("security patch=" + actualPatch);
                    append("Expected fingerprint=" + FINGERPRINT + ", patch=" + PATCH);
                    append("MODULE_MODE=" + (disableModules ? "disabled" : "normal"));
                    append("Native kernel checks remain mandatory; incorrect hardware may crash or reboot");
                    state = "WARNING";
                    return;
                }
                append("Device identity warning explicitly overridden for this boot");
            }
            Result manager = run(15, "dumpsys", "package", "me.weishu.kernelsu");
            require(manager.exit == 0 && manager.output.contains("versionCode=32680")
                    && manager.output.contains("versionName=v3.3.1"),
                    "KernelSU Manager v3.3.1 (32680) required before root attempt");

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
            Result patch = run(30, DIR + "/m08_ko_patch", DIR + "/kernelsu-original.ko",
                    patched, DIR + "/syms.txt", match.group(1), RELEASE);
            append(patch.output);
            require(patch.exit == 0 && patch.output.contains("TRACK_THRONE=patched")
                    && patch.output.contains("NOENFORCE=patched")
                    && patch.output.contains("PATCHED=227 MISSING=0"), "KernelSU patch incomplete");
            Result check = run(15, DIR + "/timer", "checkko", patched, match.group(1));
            require(check.exit == 0 && check.output.contains("[checkko] match"),
                    "patched KO does not match this boot: " + check.output);
            copyFile(new File(patched), fixedKo);
            check = run(15, DIR + "/timer", "checkko", KO_PATH, match.group(1));
            require(check.exit == 0 && check.output.contains("[checkko] match"),
                    "final KO did not pass address validation");

            append("Loading KernelSU LKM (one attempt)");
            Result load = run(150, DIR + "/timer", "capload");
            append(load.output);
            require(load.exit == 0 && load.output.contains("report=1 load_ret=0")
                    && load.output.contains("enforce=1"), "capload failed; do not retry automatically");
            require(fixedKo.delete(), "loaded, but could not remove boot-specific KO");
            oldPatched.delete();

            if (disableModules) {
                append("Disabling all KernelSU modules before late-load");
                Result disabled = run(30, "su", "-c", "sh " + DIR + "/disable_modules.sh mark");
                require(disabled.exit == 0 && disabled.output.contains("MODULES_DISABLED="),
                        "module disable failed; late-load was not started: " + disabled.output);
                append(disabled.output);
            }

            append("Starting KernelSU userspace");
            Result late = run(90, "su", "-c", DIR + "/ksud late-load --allow-shell");
            append(late.output);
            require(late.exit == 0, "ksud late-load failed");
            if (disableModules) {
                Result verify = run(15, "su", "-c", "sh " + DIR + "/disable_modules.sh verify");
                require(verify.exit == 0 && verify.output.contains("MODULES_DISABLED="),
                        "module disable markers changed during late-load: " + verify.output);
                append("Verified " + verify.output.trim());
            }
            require(hasKsuRoot(), "su did not return KernelSU uid 0");
            requireValue("SELinux after load", "Enforcing", "getenforce");
            append("SUCCESS: KernelSU uid 0, SELinux Enforcing; root lasts until reboot");
            state = "SUCCESS";
        } catch (Exception e) {
            append("FAILED: " + e.getMessage());
            state = "FAILED";
        }
    }

    private boolean hasKsuRoot() {
        try {
            Result result = run(15, "su", "-c", "id");
            return result.exit == 0 && result.output.contains("uid=0(root)")
                    && result.output.contains("u:r:ksu:s0");
        } catch (Exception e) { return false; }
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
        if (asset.equals("timer") || asset.equals("m08_ko_patch") || asset.equals("ksud"))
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

    private static Result run(int seconds, String... command) throws Exception {
        Process process = new ProcessBuilder(command).redirectErrorStream(true).start();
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
