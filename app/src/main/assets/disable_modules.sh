#!/system/bin/sh
# Mark all KernelSU modules inactive before ksud late-load executes scripts.
set -u

mode=${1-}
case "$mode" in
    mark|verify) shift ;;
    *) echo 'expected mark or verify' >&2; exit 2 ;;
esac
if [ "$#" -eq 0 ]; then
    set -- /data/adb/modules /data/adb/modules_update
fi

count=0
for root do
    if [ -L "$root" ]; then
        echo "module root is a symlink: $root" >&2
        exit 3
    fi
    [ -e "$root" ] || continue
    if [ ! -d "$root" ]; then
        echo "module root is not a directory: $root" >&2
        exit 4
    fi
    for module in "$root"/*; do
        [ -e "$module" ] || continue
        if [ -L "$module" ]; then
            echo "module is a symlink: $module" >&2
            exit 5
        fi
        [ -d "$module" ] || continue
        flag="$module/disable"
        if [ -L "$flag" ]; then
            echo "disable flag is a symlink: $flag" >&2
            exit 6
        fi
        if [ "$mode" = mark ] && [ ! -e "$flag" ]; then
            : > "$flag" || exit 7
        fi
        if [ ! -f "$flag" ]; then
            echo "disable flag missing: $flag" >&2
            exit 8
        fi
        count=$((count + 1))
    done
done
printf 'MODULES_DISABLED=%s\n' "$count"
