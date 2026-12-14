package com.ryuya.arrowsroot;

/** 「端末と環境」に表示する Manager のパッケージ情報。 */
enum ManagerInfo {
    KSU("me.weishu.kernelsu", "v3.3.2", "32767"),
    NEXT("com.rifsxd.ksunext", "v3.4.2", "33355");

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

    /** 別パッケージや過去の版の情報を混ぜず、対象の先頭のレコードだけを読む。 */
    String statusFromDump(String dump) {
        String header = "Package [" + packageName + "]";
        boolean found = false;
        String name = null;
        String code = null;
        for (String raw : dump.split("\n")) {
            String line = raw.trim();
            if (!found) {
                found = line.startsWith(header);
            } else if (line.startsWith("Package [") || (!line.isEmpty() && !raw.startsWith(" "))) {
                break;
            } else if (line.startsWith("versionCode=")) {
                code = line.substring("versionCode=".length()).split("\\s+", 2)[0];
            } else if (line.startsWith("versionName=")) {
                name = line.substring("versionName=".length());
            }
            if (name != null && code != null) {
                return versionName.equals(name) && versionCode.equals(code)
                        ? displayVersion() : MISMATCH;
            }
        }
        return "absent";
    }
}
