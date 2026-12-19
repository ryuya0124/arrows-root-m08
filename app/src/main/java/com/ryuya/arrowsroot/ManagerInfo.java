package com.ryuya.arrowsroot;

/** 「端末と環境」に表示する Manager のパッケージ情報。 */
enum ManagerInfo {
    KSU("me.weishu.kernelsu", "v3.3.2", "32767"),
    NEXT("com.rifsxd.ksunext", "v3.4.2", "33355"),
    NEXT7("com.rifsxd.ksunext", "v3.4.2-409-g8d5f83e6", "33764");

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
        return versionName + " (" + versionCode + ")";
    }

    boolean matches(String installedName, long installedCode) {
        return versionName.equals(installedName)
                && versionCode.equals(Long.toString(installedCode));
    }

    boolean matchesSpoofed(String installedName, long installedCode) {
        return this != KSU && (versionName + "-spoofed").equals(installedName)
                && versionCode.equals(Long.toString(installedCode));
    }

}
