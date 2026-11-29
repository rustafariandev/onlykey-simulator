#!/bin/bash
# Let the logged-in user run onlykey-sim's UHID backend, and use the
# simulated device's hidraw nodes.   sudo onlykey-simulator/scripts/uhid-setup.sh
#
# Installs /etc/udev/rules.d/70-onlykey-sim.rules. (UHID devices have no USB
# parent, so the usual OnlyKey udev rule, which matches USB attributes, does
# not apply to them.)
set -euo pipefail
if [ "$(id -u)" != 0 ]; then
    echo "run with sudo: sudo $0" >&2
    exit 1
fi
cat > /etc/udev/rules.d/70-onlykey-sim.rules <<'RULES'
# onlykey-sim (OnlyKey simulator), UHID backend
KERNEL=="uhid", TAG+="uaccess"
SUBSYSTEM=="hidraw", KERNELS=="0003:1D50:60FC.*", TAG+="uaccess"
RULES
modprobe uhid
udevadm control --reload
udevadm trigger --action=change /dev/uhid
echo "Installed /etc/udev/rules.d/70-onlykey-sim.rules; /dev/uhid: $(getfacl -cp /dev/uhid 2>/dev/null | grep '^user:' | tr '\n' ' ')"
