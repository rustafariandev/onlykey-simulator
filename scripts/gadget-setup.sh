#!/bin/bash
# Create the USB gadget that onlykey-sim's gadget backend drives, on dummy_hcd
# (a virtual USB controller pair: the gadget is plugged into this machine).
#
#   sudo onlykey-simulator/scripts/gadget-setup.sh [USER]
#
# USER (default: the sudo caller) gets the FunctionFS endpoints and the
# gadget's UDC attribute, so onlykey-sim then runs without root. The setup
# lasts until reboot or gadget-teardown.sh.
set -euo pipefail

if [ "$(id -u)" != 0 ]; then
    echo "run with sudo: sudo $0" >&2
    exit 1
fi
OWNER=${1:-${SUDO_USER:-}}
if [ -z "$OWNER" ] || [ "$OWNER" = root ]; then
    echo "usage: sudo $0 USER   (the user who will run onlykey-sim)" >&2
    exit 1
fi
OWNER_UID=$(id -u "$OWNER")
OWNER_GID=$(id -g "$OWNER")

GADGET=/sys/kernel/config/usb_gadget/onlykey-sim
FFS=/run/onlykey-sim/ffs

modprobe libcomposite
modprobe usb_f_fs
# Create a dummy UDC unless one exists. (dummy_hcd is part of the stock
# Fedora/Debian/Ubuntu kernels; it is high speed by default.)
if ! ls /sys/class/udc 2>/dev/null | grep -q dummy_udc; then
    modprobe dummy_hcd
fi
mountpoint -q /sys/kernel/config || mount -t configfs none /sys/kernel/config

if [ ! -d "$GADGET" ]; then
    mkdir "$GADGET"
    cd "$GADGET"
    # Device descriptor values of the real OnlyKey (OnlyKey-Firmware/usb_desc.[ch]).
    echo 0x1d50 > idVendor
    echo 0x60fc > idProduct
    echo 0x0100 > bcdDevice
    echo 0x0200 > bcdUSB
    echo 0x00 > bDeviceClass
    mkdir strings/0x409
    echo CRYPTOTRUST > strings/0x409/manufacturer
    echo ONLYKEY > strings/0x409/product
    echo 1000000000 > strings/0x409/serialnumber
    mkdir configs/c.1
    echo 0x80 > configs/c.1/bmAttributes
    echo 100 > configs/c.1/MaxPower
    mkdir functions/ffs.onlykey
    ln -s functions/ffs.onlykey configs/c.1/
fi

mkdir -p "$FFS"
if ! mountpoint -q "$FFS"; then
    mount -t functionfs -o uid="$OWNER_UID",gid="$OWNER_GID" onlykey "$FFS"
fi
chown "$OWNER_UID:$OWNER_GID" /run/onlykey-sim "$GADGET/UDC"

echo "Gadget ready. As $OWNER, run:  onlykey-simulator/build/onlykey-sim"
echo "UDCs: $(ls /sys/class/udc | tr '\n' ' ')"
