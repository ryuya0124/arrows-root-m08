#!/system/bin/sh
# Run from adb shell as uid 2000. Review this script before using `run`.
set -eu

DIR=/data/local/tmp/arrowsroot-m08
KO=/data/local/tmp/kernelsu.ko
RELEASE=6.1.157-android14-11-g14047afecd8b-ab16012876
FINGERPRINT=FCNT/M08/fuji:16/W1VH36H.80-34-2-2-1-12-4/561d40-7d46d8:user/release-keys
PATCH=2026-11-01
NEXT_CERT_SHA256=79e590113c4c4c0c222978e413a5faa801666957b1212a328e46c00c69821bf7
NEXT_KSUD_SHA256=2771a2ae989b522b5d70f3288ad5a2f379488962d09c1fe11e13a745eba89362
NEXT7_KSUD_SHA256=6c5ffd05eaef8c37ef5f6d9254093902752963aa8f123aa7a17a004864604568

fail() { echo "ERROR: $*" >&2; exit 1; }
need() { [ "$1" = "$2" ] || fail "$3: expected '$2', got '$1'"; }
has_root() {
    root_id=$(su -c id 2>/dev/null) || root_id=
    if ! printf '%s\n' "$root_id" | grep -Fq 'uid=0(root)'; then
        [ "${variant:-}" = next7 ] && [ -x "$DIR/ksud-next7" ] || return 1
        root_id=$(root_run id 2>/dev/null) || return 1
    fi
    printf '%s\n' "$root_id" | grep -Fq 'uid=0(root)' &&
        printf '%s\n' "$root_id" | grep -Fq 'u:r:ksu:s0'
}
root_run() {
    if [ "$variant" != next7 ] || [ "${next7_late_loaded:-0}" -eq 1 ]; then
        su -c "$1"
        return $?
    fi
    root_output=$(printf '%s\n' "$1" 'rc=$?' 'echo __M08_ROOT_RC__=$rc' exit |
        "$DIR/ksud-$variant" debug su 2>&1) || {
        printf '%s\n' "$root_output" >&2
        return 1
    }
    root_rc=$(printf '%s\n' "$root_output" |
        sed -n 's/^__M08_ROOT_RC__=\([0-9][0-9]*\)$/\1/p' | tail -n 1)
    [ -n "$root_rc" ] || return 1
    printf '%s\n' "$root_output" | sed '/^__M08_ROOT_RC__=/d'
    return "$root_rc"
}
valid_slide() {
    printf '%s\n' "$1" | grep -Eq '^0x[0-9a-fA-F]+$' || return 1
    # Android /system/bin/sh can wrap 64-bit values in arithmetic expansion.
    # Check 0 < slide < 0x8000000000 and 2 MiB alignment as hex text instead.
    hex=$(printf '%s' "${1#0x}" | tr 'A-F' 'a-f')
    case "$hex" in 0|0*) return 1 ;; esac
    [ "${#hex}" -le 10 ] || return 1
    if [ "${#hex}" -eq 10 ]; then
        case "$hex" in [1-7]*) ;; *) return 1 ;; esac
    fi
    case "$hex" in *[02468ace]00000) ;; *) return 1 ;; esac
}
package_version() {
    package_info=$(dumpsys package "$1" 2>/dev/null | awk '
        /^[[:space:]]*versionCode=/ && code == "" {
            code = $1
            sub(/^versionCode=/, "", code)
        }
        /^[[:space:]]*versionName=/ && name == "" {
            name = $1
            sub(/^versionName=/, "", name)
        }
        code != "" && name != "" { print code "\n" name; exit }
    ')
    installed_code=$(printf '%s\n' "$package_info" | sed -n '1p')
    installed_name=$(printf '%s\n' "$package_info" | sed -n '2p')
    [ -n "$installed_code" ] && [ -n "$installed_name" ]
}
next7_version_compatible() {
    case "$1" in ''|*[!0-9]*) return 1 ;; esac
    [ "$1" -ge 33808 ] || return 1
    version_parts=$(printf '%s\n' "$2" |
        sed -n 's/^v\([0-9][0-9]*\)\.\([0-9][0-9]*\)\.\([0-9][0-9]*\)$/\1 \2 \3/p')
    [ -n "$version_parts" ] || return 1
    set -- $version_parts
    [ "$1" -gt 3 ] || { [ "$1" -eq 3 ] && [ "$2" -ge 5 ]; }
}
matches_manager_version() {
    if [ "$variant" = next7 ]; then
        next7_version_compatible "$1" "$2"
    else
        [ "$1" = "$manager_code" ] && [ "$2" = "$manager_version" ]
    fi
}
official_next_signer() {
    sign_apk=$(pm path --user 0 "$1" 2>/dev/null |
        sed -n '1s/^package://p')
    [ -n "$sign_apk" ] && [ -r "$sign_apk" ] || return 1
    sign_output=$($DIR/ksud-$variant debug get-sign "$sign_apk" 2>/dev/null) || return 1
    sign_hash=$(printf '%s\n' "$sign_output" |
        sed -n 's/^size: 0x[0-9a-fA-F]*, hash: \([0-9a-f]*\)$/\1/p')
    [ "$sign_hash" = "$NEXT_CERT_SHA256" ]
}
detect_manager() {
    if [ "$variant" = next ] || [ "$variant" = next7 ]; then
        manager_package=com.rifsxd.ksunext
        if [ "$variant" = next7 ]; then
            manager_code=33808
            manager_version=v3.5.0
            patched_count=250
            expected_ksud_hash=$NEXT7_KSUD_SHA256
        else
            manager_code=33355
            manager_version=v3.4.2
            patched_count=229
            expected_ksud_hash=$NEXT_KSUD_SHA256
        fi
    else
        manager_package=me.weishu.kernelsu
        manager_code=32767
        manager_version=v3.3.2
        patched_count=244
    fi
    if [ "$variant" = ksu ]; then
        [ "$force_spoofed" -eq 0 ] || fail 'KernelSU does not have a spoofed Manager choice'
        package_version "$manager_package" &&
            matches_manager_version "$installed_code" "$installed_name" ||
            fail "$manager_package $manager_version ($manager_code) is required"
        return 0
    fi

    # Check the bundled ksud before using it to verify either official APK signer.
    [ -x "$DIR/ksud-$variant" ] || fail 'matching ksud is required to inspect spoofed Managers'
    actual_ksud_hash=$(sha256sum "$DIR/ksud-$variant" | cut -d ' ' -f 1)
    need "$actual_ksud_hash" "$expected_ksud_hash" 'KernelSU Next ksud SHA-256'
    if [ "$force_spoofed" -eq 0 ] && package_version "$manager_package"; then
        if matches_manager_version "$installed_code" "$installed_name" &&
            official_next_signer "$manager_package"; then
            manager_version=$installed_name
            manager_code=$installed_code
            return 0
        fi
    fi

    for candidate in $(pm list packages --show-versioncode --user 0 2>/dev/null |
        sed -n 's/^package:\([^ ]*\) versionCode:\([0-9][0-9]*\)$/\1 \2/p' |
        awk -v min="$manager_code" -v v="$variant" \
            '($2 == min || (v == "next7" && $2 > min)) {print $1}'); do
        [ "$candidate" != com.rifsxd.ksunext ] || continue
        printf '%s\n' "$candidate" | grep -Eq '^[A-Za-z_][A-Za-z0-9_.]*$' || continue
        package_version "$candidate" || continue
        case "$installed_name" in *-spoofed) ;; *) continue ;; esac
        base_version=${installed_name%-spoofed}
        matches_manager_version "$installed_code" "$base_version" || continue
        official_next_signer "$candidate" || continue
        manager_package=$candidate
        manager_version=$installed_name
        manager_code=$installed_code
        return 0
    done
    fail "official KernelSU Next Manager $manager_version ($manager_code or newer for UAPI 7) is required"
}

mode=${1-}
case "$mode" in check|run|manager) shift ;; *) fail 'usage: adb-root-device.sh check|run|manager [--next|--next7] [--spoofed] [--disable-modules] [--ignore-device-warning]' ;; esac
disable_modules=0
ignore_warning=0
variant=ksu
force_spoofed=0
for option do
    case "$option" in
        --next) variant=next ;;
        --next7) variant=next7 ;;
        --spoofed) force_spoofed=1 ;;
        --susfs) fail 'SuSFS is now a separate module; install its v2.4.0 ZIP and use KernelSU soft reboot' ;;
        --disable-modules) disable_modules=1 ;;
        --ignore-device-warning) ignore_warning=1 ;;
        *) fail "unknown option: $option" ;;
    esac
done

need "$(id -u)" 2000 'ADB shell uid'
if [ "$mode" = manager ]; then
    detect_manager
    echo "Manager: $manager_package $manager_version ($manager_code)"
    exit 0
fi
need "$(uname -r)" "$RELEASE" 'kernel'
need "$(getprop ro.boot.flash.locked)" 1 'bootloader lock'
need "$(getenforce)" Enforcing 'SELinux'

if has_root; then
    echo 'KernelSU root is already active; no changes made.'
    exit 0
fi
if [ -r /proc/modules ] && grep -q '^kernelsu ' /proc/modules; then
    fail 'KernelSU module is already loaded but shell root is unavailable; do not load it again'
fi

actual_fingerprint=$(getprop ro.build.fingerprint)
actual_patch=$(getprop ro.build.version.security_patch)
if [ "$actual_fingerprint" != "$FINGERPRINT" ] || [ "$actual_patch" != "$PATCH" ]; then
    echo "fingerprint: $actual_fingerprint" >&2
    echo "patch: $actual_patch" >&2
    if [ "$ignore_warning" -ne 1 ]; then
        fail 'device identity differs; review it before using --ignore-device-warning'
    fi
    echo 'Device identity warning explicitly overridden; kernel checks remain mandatory.'
fi

detect_manager
manager_appid=0
if [ "$variant" != ksu ]; then
    manager_appid=$(pm list packages -U --user 0 |
        awk -v name="package:$manager_package" '$1 == name { sub(/^uid:/, "", $2); print $2; exit }')
    case "$manager_appid" in ''|*[!0-9]*) fail 'selected Manager app ID unavailable' ;; esac
    [ "$manager_appid" -ge 10000 ] && [ "$manager_appid" -le 19999 ] ||
        fail "invalid selected Manager app ID: $manager_appid"
fi
[ -d "$DIR" ] || fail "assets missing: $DIR"
(cd "$DIR" && sha256sum -cs adb-assets.sha256) || fail 'asset SHA-256 verification failed'
for tool in timer m08_ko_patch "ksud-$variant"; do
    [ -x "$DIR/$tool" ] || fail "not executable: $tool"
done

build=$($DIR/timer build 2>&1) || fail 'timer build profile failed'
printf '%s\n' "$build" | grep -Fq "$RELEASE" || fail 'timer build profile mismatch'
boot_id=$(cat /proc/sys/kernel/random/boot_id) || fail 'cannot read boot ID'
printf '%s\n' "$boot_id" | grep -Eq '^[0-9a-f-]{36}$' || fail 'invalid boot ID'
marker=$DIR/attempt.boot
if [ -f "$marker" ] && [ "$(cat "$marker")" = "$boot_id" ]; then
    fail 'this boot was already attempted; do not retry in the same boot'
fi

if [ "$mode" = check ]; then
    echo 'Preflight passed. No root attempt was made.'
    exit 0
fi

printf '%s\n' "$boot_id" > "$marker" || fail 'cannot write attempt marker'
rm -f "$KO" "$DIR/kernelsu-patched.ko" "$DIR/susfs-guard-patched.ko" || fail 'cannot remove old staged KO'

echo 'Measuring this boot KASLR slide...'
leak=$($DIR/timer leak 2>&1) || fail 'slide probe failed; do not retry in this boot'
printf '%s\n' "$leak"
printf '%s\n' "$leak" | grep -Fq 'leak-only run complete' || fail 'slide probe incomplete'
slide=$(printf '%s\n' "$leak" | sed -n 's/.*full_slide=\(0x[0-9a-fA-F]*\).*/\1/p' | head -n 1)
valid_slide "$slide" || fail 'invalid or missing full KASLR slide'

patched=$DIR/kernelsu-patched.ko
patch_output=$($DIR/m08_ko_patch "$DIR/kernelsu-$variant-original.ko" "$patched" \
    "$DIR/syms.txt" "$slide" "$RELEASE" 2>&1) || fail 'KernelSU patch failed'
printf '%s\n' "$patch_output"
printf '%s\n' "$patch_output" | grep -Fq 'TRACK_THRONE=patched' || fail 'throne patch missing'
printf '%s\n' "$patch_output" | grep -Fq 'NOENFORCE=patched' || fail 'SELinux patch missing'
printf '%s\n' "$patch_output" | grep -Fq "PATCHED=$patched_count MISSING=0" || fail 'symbol patch incomplete'
check=$($DIR/timer checkko "$patched" "$slide" 2>&1) || fail 'patched KO address check failed'
printf '%s\n' "$check" | grep -Fq '[checkko] match' || fail 'patched KO address mismatch'
cp "$patched" "$KO" || fail 'cannot copy KO to loader path'
cmp -s "$patched" "$KO" || fail 'KO copy mismatch'
check=$($DIR/timer checkko "$KO" "$slide" 2>&1) || fail 'final KO address check failed'
printf '%s\n' "$check" | grep -Fq '[checkko] match' || fail 'final KO address mismatch'

echo 'Loading KernelSU LKM...'
if load=$($DIR/timer capload "$manager_appid" 2>&1); then
    :
else
    printf '%s\n' "$load" >&2
    fail 'capload failed; do not retry in this boot'
fi
printf '%s\n' "$load"
printf '%s\n' "$load" | grep -Fq 'report=1 load_ret=0' || fail 'LKM load result mismatch'
printf '%s\n' "$load" | grep -Fq 'enforce=1' || fail 'SELinux state mismatch after load'
if [ "$variant" != ksu ]; then
    printf '%s\n' "$load" | grep -Fq "MANAGER_APPID=$manager_appid" ||
        fail 'selected Manager app ID was not verified by the loader'
fi
rm -f "$KO" "$patched" || fail 'loaded, but could not remove boot-specific KO'

if [ "$disable_modules" -eq 1 ]; then
    root_run "sh $DIR/disable_modules.sh mark" || fail 'module disable failed; late-load not started'
fi
if [ "$variant" != ksu ]; then
    root_run "$DIR/ksud-$variant late-load --allow-shell --package-name $manager_package" || fail 'ksud late-load failed'
    if [ "$variant" = next7 ]; then next7_late_loaded=1; fi
    if [ "$manager_package" != com.rifsxd.ksunext ]; then
        launcher=$(cmd package resolve-activity --brief -a android.intent.action.MAIN \
            -c android.intent.category.LAUNCHER -p "$manager_package" 2>/dev/null |
            tail -n 1) || launcher=
        case "$launcher" in
            "$manager_package"/*) am start -n "$launcher" ||
                echo 'WARNING: open spoofed Manager manually' >&2 ;;
            *) echo 'WARNING: spoofed Manager launcher not found; open it manually' >&2 ;;
        esac
    fi
else
    root_run "$DIR/ksud-ksu late-load --allow-shell" || fail 'ksud late-load failed'
fi
if [ "$disable_modules" -eq 1 ]; then
    root_run "sh $DIR/disable_modules.sh verify" || fail 'module disable markers changed'
fi
has_root || fail 'KernelSU uid 0 was not available'
need "$(getenforce)" Enforcing 'SELinux after load'
echo "SUCCESS: $manager_package uid 0, SELinux Enforcing; root lasts until reboot."
