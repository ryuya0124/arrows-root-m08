package com.ryuya.arrowsroot;

import android.app.Instrumentation;
import android.os.Bundle;

/** Detect the official spoofed v3.4.2 APK on an isolated emulator, without starting root. */
public final class ManagerDiscoveryInstrumentation extends Instrumentation {
    @Override public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        start();
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        int code;
        try {
            ManagerDiscovery.Result manager = ManagerDiscovery.find(
                    getTargetContext().getPackageManager(), ManagerInfo.NEXT);
            if (!manager.ready || ManagerInfo.NEXT.packageName.equals(manager.packageName)
                    || !"v3.4.2-spoofed".equals(manager.versionName)
                    || manager.versionCode != 33355) {
                throw new AssertionError("Spoofed Manager not detected: "
                        + manager.packageName + " " + manager.versionName + " " + manager.versionCode);
            }
            result.putString("detected_package", manager.packageName);
            result.putString("detected_version", manager.versionName);
            code = -1;
        } catch (Throwable error) {
            result.putString("error", error.toString());
            code = 0;
        }
        finish(code, result);
    }
}
