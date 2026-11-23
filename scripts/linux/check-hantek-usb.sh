#!/bin/sh
set -eu

if [ "$#" -ne 2 ]; then
    printf 'Usage: %s /path/to/librescope_acqd existing-output-directory\n' "$0" >&2
    exit 2
fi

daemon=$1
if [ ! -x "$daemon" ] || [ ! -d "$2" ]; then
    printf 'An executable daemon and an existing output directory are required.\n' >&2
    exit 2
fi

# Check access through libusb before configuring acquisition.
"$daemon" --inspect-usb
output=$(mktemp -d "${2%/}/hantek-usb.XXXXXXXX")
printf 'Captures and logs: %s\n' "$output"

capture() {
    mode=$1
    shift
    file=$output/$mode.lsrec
    if ! "$daemon" --device usb --mode "$mode" --channels 1 --storage raw \
        --duration 5 --output "$file" --verify "$@" >"$output/$mode.log" 2>&1; then
        cat "$output/$mode.log" >&2
        return 1
    fi
    # Print any gap location before strict verification returns a failure.
    "$daemon" --scan-gaps "$file"
    "$daemon" --verify-file "$file"
}

capture triggered --rate 1 --trigger normal
capture roll --rate 10
capture scan --rate 10
