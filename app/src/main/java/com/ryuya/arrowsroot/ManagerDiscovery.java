package com.ryuya.arrowsroot;

import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.content.pm.SigningInfo;

import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/** Shizuku shell UID から、実際にインストールされた Manager を探す。 */
final class ManagerDiscovery {
    // KernelSU-Next v3.4.2/v3.5.0 の公式通常版と spoofed 版に共通する署名証明書。
    private static final String NEXT_CERT_SHA256 =
            "79e590113c4c4c0c222978e413a5faa801666957b1212a328e46c00c69821bf7";

    static final class Result {
        final String packageName;
        final String versionName;
        final long versionCode;
        final boolean ready;
        final boolean found;

        Result(PackageInfo info, boolean ready) {
            packageName = info.packageName;
            versionName = info.versionName;
            versionCode = info.getLongVersionCode();
            this.ready = ready;
            found = true;
        }

        private Result() {
            packageName = null;
            versionName = null;
            versionCode = 0;
            ready = false;
            found = false;
        }
    }

    private ManagerDiscovery() { }

    static Result findStandard(PackageManager pm, ManagerInfo manager) {
        try {
            PackageInfo standard = pm.getPackageInfo(manager.packageName,
                    PackageManager.PackageInfoFlags.of(manager == ManagerInfo.KSU
                            ? 0 : PackageManager.GET_SIGNING_CERTIFICATES));
            return new Result(standard,
                    manager.matches(standard.versionName, standard.getLongVersionCode())
                            && (manager == ManagerInfo.KSU
                            || hasOfficialNextSigner(standard.signingInfo)));
        } catch (PackageManager.NameNotFoundException ignored) {
            return new Result();
        }
    }

    static Result find(PackageManager pm, ManagerInfo manager) {
        Result mismatch = findStandard(pm, manager);
        if (mismatch.ready) return mismatch;
        // Generic status probes prefer the standard package. Explicit UI choices
        // use findStandard or findSpoofed and then set the selected manager app ID.
        if (manager == ManagerInfo.KSU || mismatch.found) return mismatch;

        Result spoofed = findSpoofed(pm, manager);
        return spoofed.found ? spoofed : mismatch;
    }

    /** Report an installed official spoofed Manager even if standard is present. */
    static Result findSpoofed(PackageManager pm, ManagerInfo manager) {
        Result mismatch = new Result();
        if (manager == ManagerInfo.KSU) return mismatch;

        // Shell UID can enumerate installed packages without QUERY_ALL_PACKAGES in our APK.
        // Narrow by the upstream spoof script's version suffix before reading certificates.
        for (PackageInfo installed : pm.getInstalledPackages(
                PackageManager.PackageInfoFlags.of(0))) {
            if (installed.packageName.equals(manager.packageName)
                    || installed.versionName == null
                    || !installed.versionName.endsWith("-spoofed")) continue;
            try {
                PackageInfo signed = pm.getPackageInfo(installed.packageName,
                        PackageManager.PackageInfoFlags.of(PackageManager.GET_SIGNING_CERTIFICATES));
                if (!hasOfficialNextSigner(signed.signingInfo)) continue;
                Result candidate = new Result(signed,
                        manager.matchesSpoofed(signed.versionName, signed.getLongVersionCode()));
                if (candidate.ready) return candidate;
                if (!mismatch.found) mismatch = candidate;
            } catch (PackageManager.NameNotFoundException ignored) {
                // Package was removed between enumeration and inspection.
            }
        }
        return mismatch;
    }

    private static boolean hasOfficialNextSigner(SigningInfo info) {
        if (info == null || info.hasMultipleSigners()) return false;
        Signature[] signers = info.getApkContentsSigners();
        if (signers == null || signers.length != 1) return false;
        try {
            byte[] hash = MessageDigest.getInstance("SHA-256").digest(signers[0].toByteArray());
            StringBuilder hex = new StringBuilder(hash.length * 2);
            for (byte b : hash) hex.append(String.format(java.util.Locale.ROOT, "%02x", b & 0xff));
            return NEXT_CERT_SHA256.equals(hex.toString());
        } catch (NoSuchAlgorithmException impossible) {
            throw new IllegalStateException(impossible);
        }
    }
}
