package com.ryuya.arrowsroot;

import android.app.Instrumentation;
import android.os.Bundle;

/** Detect the official spoofed v3.5.0 APK on an isolated emulator, without starting root. */
public final class ManagerDiscoveryInstrumentation extends Instrumentation {
    @Override public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        start();
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        int code;
        try {
            if (!ManagerInfo.NEXT7.matches("v3.5.0", 33808)
                    || !ManagerInfo.NEXT7.matches("v3.5.1", 33809)
                    || !ManagerInfo.NEXT7.matchesSpoofed("v4.0.0-spoofed", 40000)
                    || ManagerInfo.NEXT7.matches("v3.4.2", 33764)
                    || ManagerInfo.NEXT7.matches("v3.5.0", 33764)
                    || ManagerInfo.NEXT7.matches("v3.5.0-rc1", 33808)) {
                throw new AssertionError("KernelSU Next v3.5.0 minimum version check failed");
            }
            ManagerDiscovery.Result standard = ManagerDiscovery.findStandard(
                    getTargetContext().getPackageManager(), ManagerInfo.NEXT7);
            ManagerDiscovery.Result manager = ManagerDiscovery.findSpoofed(
                    getTargetContext().getPackageManager(), ManagerInfo.NEXT7);
            if (!standard.ready || !ManagerInfo.NEXT7.packageName.equals(standard.packageName)) {
                throw new AssertionError("Standard Manager not detected");
            }
            if (!manager.ready || ManagerInfo.NEXT7.packageName.equals(manager.packageName)
                    || !"v3.5.0-spoofed".equals(manager.versionName)
                    || manager.versionCode != 33808) {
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
