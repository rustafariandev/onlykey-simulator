#!/bin/bash
# Remove the gadget made by gadget-setup.sh.   sudo onlykey-simulator/scripts/gadget-teardown.sh
set -uo pipefail
if [ "$(id -u)" != 0 ]; then
    echo "run with sudo: sudo $0" >&2
    exit 1
fi
GADGET=/sys/kernel/config/usb_gadget/onlykey-sim
FFS=/run/onlykey-sim/ffs

if [ -d "$GADGET" ]; then
    echo "" > "$GADGET/UDC" 2>/dev/null
fi
mountpoint -q "$FFS" && umount "$FFS"
if [ -d "$GADGET" ]; then
    rm -f "$GADGET/configs/c.1/ffs.onlykey"
    rmdir "$GADGET/functions/ffs.onlykey" "$GADGET/configs/c.1/strings/0x409" 2>/dev/null
    rmdir "$GADGET/configs/c.1" "$GADGET/strings/0x409" "$GADGET"
fi
rmdir "$FFS" /run/onlykey-sim 2>/dev/null
# Unload dummy_hcd only if nothing else uses it.
modprobe -r dummy_hcd 2>/dev/null
echo "Gadget removed."
