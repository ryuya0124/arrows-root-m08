#!/system/bin/sh
# Run from adb shell as uid 2000. Review this script before using `run`.
set -eu

DIR=/data/local/tmp/arrowsroot-m08
KO=/data/local/tmp/kernelsu.ko
RELEASE=6.1.157-android14-11-g14047afecd8b-ab16012876
FINGERPRINT=FCNT/M08/fuji:16/W1VH36H.80-34-2-2-1-12-4/561d40-7d46d8:user/release-keys
PATCH=2026-11-01

fail() { echo "ERROR: $*" >&2; exit 1; }
need() { [ "$1" = "$2" ] || fail "$3: expected '$2', got '$1'"; }
has_root() {
    root_id=$(su -c id 2>/dev/null) || return 1
    printf '%s\n' "$root_id" | grep -Fq 'uid=0(root)' &&
        printf '%s\n' "$root_id" | grep -Fq 'u:r:ksu:s0'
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

mode=${1-}
case "$mode" in check|run) shift ;; *) fail 'usage: adb-root-device.sh check|run [--disable-modules] [--ignore-device-warning]' ;; esac
disable_modules=0
ignore_warning=0
for option do
    case "$option" in
        --disable-modules) disable_modules=1 ;;
        --ignore-device-warning) ignore_warning=1 ;;
        *) fail "unknown option: $option" ;;
    esac
done

need "$(id -u)" 2000 'ADB shell uid'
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

manager=$(dumpsys package me.weishu.kernelsu) || fail 'cannot inspect KernelSU Manager'
printf '%s\n' "$manager" | grep -Fq 'versionCode=32680' || fail 'KernelSU Manager versionCode 32680 is required'
printf '%s\n' "$manager" | grep -Fq 'versionName=v3.3.1' || fail 'KernelSU Manager v3.3.1 is required'
[ -d "$DIR" ] || fail "assets missing: $DIR"
(cd "$DIR" && sha256sum -cs adb-assets.sha256) || fail 'asset SHA-256 verification failed'
for tool in timer m08_ko_patch ksud; do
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
rm -f "$KO" "$DIR/kernelsu-patched.ko" || fail 'cannot remove old staged KO'

echo 'Measuring this boot KASLR slide...'
leak=$($DIR/timer leak 2>&1) || fail 'slide probe failed; do not retry in this boot'
printf '%s\n' "$leak"
printf '%s\n' "$leak" | grep -Fq 'leak-only run complete' || fail 'slide probe incomplete'
slide=$(printf '%s\n' "$leak" | sed -n 's/.*full_slide=\(0x[0-9a-fA-F]*\).*/\1/p' | head -n 1)
valid_slide "$slide" || fail 'invalid or missing full KASLR slide'

patched=$DIR/kernelsu-patched.ko
patch_output=$($DIR/m08_ko_patch "$DIR/kernelsu-original.ko" "$patched" \
    "$DIR/syms.txt" "$slide" "$RELEASE" 2>&1) || fail 'KernelSU patch failed'
printf '%s\n' "$patch_output"
printf '%s\n' "$patch_output" | grep -Fq 'TRACK_THRONE=patched' || fail 'throne patch missing'
printf '%s\n' "$patch_output" | grep -Fq 'NOENFORCE=patched' || fail 'SELinux patch missing'
printf '%s\n' "$patch_output" | grep -Fq 'PATCHED=227 MISSING=0' || fail 'symbol patch incomplete'
check=$($DIR/timer checkko "$patched" "$slide" 2>&1) || fail 'patched KO address check failed'
printf '%s\n' "$check" | grep -Fq '[checkko] match' || fail 'patched KO address mismatch'
cp "$patched" "$KO" || fail 'cannot copy KO to loader path'
cmp -s "$patched" "$KO" || fail 'KO copy mismatch'
check=$($DIR/timer checkko "$KO" "$slide" 2>&1) || fail 'final KO address check failed'
printf '%s\n' "$check" | grep -Fq '[checkko] match' || fail 'final KO address mismatch'

echo 'Loading KernelSU LKM...'
load=$($DIR/timer capload 2>&1) || fail 'capload failed; do not retry in this boot'
printf '%s\n' "$load"
printf '%s\n' "$load" | grep -Fq 'report=1 load_ret=0' || fail 'LKM load result mismatch'
printf '%s\n' "$load" | grep -Fq 'enforce=1' || fail 'SELinux state mismatch after load'
rm -f "$KO" "$patched" || fail 'loaded, but could not remove boot-specific KO'

if [ "$disable_modules" -eq 1 ]; then
    su -c "sh $DIR/disable_modules.sh mark" || fail 'module disable failed; late-load not started'
fi
su -c "$DIR/ksud late-load --allow-shell" || fail 'ksud late-load failed'
if [ "$disable_modules" -eq 1 ]; then
    su -c "sh $DIR/disable_modules.sh verify" || fail 'module disable markers changed'
fi
has_root || fail 'KernelSU uid 0 was not available'
need "$(getenforce)" Enforcing 'SELinux after load'
echo 'SUCCESS: KernelSU uid 0, SELinux Enforcing; root lasts until reboot.'
