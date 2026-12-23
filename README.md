## :video_game::penguin: REG Rescue :video_game::penguin:
REG-Rescue is a rescue/update rootfs for [REG-Linux](https://github.com/REG-Linux/) 

The small system REG-Linux boots to apply upgrades (update mode) or when
something went wrong (rescue mode: `/boot/REG_RESCUE`).

### Rescue mode

The console opens the rescue menu (`reg-rescue`): disk and system
information, disk check and repair, reset of the system overlay or of REG
settings (moved aside, not deleted), saving logs to `/boot/logs`, reading
the last update log, retrying an interrupted upgrade, USB mode, a shell,
reboot and power off.

The menu works without a keyboard: move with the d-pad, left stick or volume
keys, pick with A, Start or Power (any button on a generic USB pad), go
back with Select. Every action asks
again, starting on No. Arrows, Enter and the item's number or letter work
from a keyboard. The shell still needs one.

Rescue mode also starts ADB on the USB port: from a PC, run
`adb shell reg-rescue` for the menu, `adb shell` for a root shell or `adb pull`
for logs. For MTP instead, pick it in the rescue menu (USB connection) or set
`system.usb.gadget.adb=0` in `/boot/system-boot.conf`. MTP mounts SHARE on
`/userdata` and shows the whole root folder (`/`): games and saves in
`/userdata`, the boot partition in `/boot`. The same menu item turns USB off;
REG's own USB switches don't affect rescue. USB stays off in update mode.

To enter rescue from a PC, create an empty `REG_RESCUE` file on the boot
partition: the next boot goes to rescue, once. REG itself has no ADB: there,
use SSH over the USB network link (`USB_GADGET_NET` service, `10.55.0.1` unless
`system.usb.gadget.net.ip` in `system-boot.conf` says otherwise).
