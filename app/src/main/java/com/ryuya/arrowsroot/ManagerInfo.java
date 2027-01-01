package com.ryuya.arrowsroot;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** 「端末と環境」に表示する Manager のパッケージ情報。 */
enum ManagerInfo {
    KSU("me.weishu.kernelsu", "v3.3.2", "32767"),
    NEXT("com.rifsxd.ksunext", "v3.4.2", "33355"),
    NEXT7("com.rifsxd.ksunext", "v3.5.0", "33808");

    private static final Pattern STABLE_VERSION = Pattern.compile("v(\\d+)\\.(\\d+)\\.(\\d+)");

    static final String MISMATCH = "installed (version mismatch)";
    final String packageName;
    private final String versionName;
    private final String versionCode;

    ManagerInfo(String packageName, String versionName, String versionCode) {
        this.packageName = packageName;
        this.versionName = versionName;
        this.versionCode = versionCode;
    }

    String displayVersion() {
        return versionName + (this == NEXT7 ? "+ (" + versionCode + "+)"
                : " (" + versionCode + ")");
    }

    boolean matches(String installedName, long installedCode) {
        if (this == NEXT7) {
            if (installedCode < 33808 || installedName == null) return false;
            Matcher match = STABLE_VERSION.matcher(installedName);
            if (!match.matches()) return false;
            try {
                int major = Integer.parseInt(match.group(1));
                int minor = Integer.parseInt(match.group(2));
                int patch = Integer.parseInt(match.group(3));
                return major > 3 || major == 3 && (minor > 5 || minor == 5 && patch >= 0);
            } catch (NumberFormatException ignored) {
                return false;
            }
        }
        return versionName.equals(installedName)
                && versionCode.equals(Long.toString(installedCode));
    }

    boolean matchesSpoofed(String installedName, long installedCode) {
        return this != KSU && installedName != null
                && installedName.endsWith("-spoofed")
                && matches(installedName.substring(0, installedName.length() - 8), installedCode);
    }

}
