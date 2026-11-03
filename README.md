# synaTudor for Synaptics 06cb:00da (ThinkPad E14 / E15 Gen 2)
This is a fork of [Popax21/synaTudor](https://github.com/Popax21/synaTudor) that
runs the fingerprint sensor `06cb:00da` found in the ThinkPad E14 Gen 2 and
E15 Gen 2. It relinks Lenovo's driver package `r16sf12w.exe` (Synaptics driver
v108, the only one whose INF lists `PID_00DA`) instead of the upstream
`r19fp02w.exe` (v104, `06cb:00be` only).

**This fork supports only `06cb:00da`.** For `06cb:00be` use upstream.

### Status
Tested on a ThinkPad E14 Gen 2 (Manjaro, kernel 7.2, `libfprint-tod-git`
1.95.1+tod1, fprintd 1.94.5, KDE Plasma 6.7):
- pairing, enroll and verify with fprintd;
- KDE lock screen, SDDM login and polkit by fingerprint;
- suspend/resume;
- recovery after a host process crash, without restarting fprintd.

Upstream issue: [Popax21/synaTudor#57](https://github.com/Popax21/synaTudor/issues/57).

### Changes against upstream
- Driver package `r16sf12w.exe` (checked by SHA-1), DLLs `synaFpAdapter108.dll`
  and `synaWudfBioUsb108.dll`, USB ID `06cb:00da` in the libfprint module, the
  udev rule and the CLI default.
- Win32 emulation needed by driver v108: USER32 windows and thread message
  queues (with `WM_QUIT`), power and WTS session notifications,
  `CallNtPowerInformation`, registry enumeration, `CM_*` and other stubs,
  `GetModuleHandle(NULL)`, `GetModuleHandleExW(FROM_ADDRESS)`,
  `FreeLibraryAndExitThread`.
- WDF: `WdfDevice{Assign,AllocAndQuery,Query}InterfaceProperty`; no double
  destruction of child objects.
- Timed waits on events and threads use absolute deadlines.
- Build: the libfprint module is optional (`-DLIBFPRINT_TOD=false` builds only
  the CLI); the duplicate `DBGWDF` option is gone; the udev rule is installed
  into `rules.d` and no longer references the `plugdev` group.
- Fixes taken from the open upstream PR
  [#68](https://github.com/Popax21/synaTudor/pull/68) (authors kept): retry
  identify after a bad capture instead of `abort()`, a real
  `WdfUsbTargetPipeAbortSynchronously`, restarting a dead host process, and
  several emulation bug fixes.

### Installation (Arch Linux)
```sh
paru -S libfprint-tod-git fprintd      # or another AUR helper
sudo pacman -S --needed meson ninja innoextract wget libusb libgusb json-glib libcap libseccomp openssl
git clone https://github.com/acidroper/synaTudor.git
cd synaTudor
arch-meson build
meson compile -C build
sudo meson install -C build
sudo udevadm control --reload && sudo udevadm trigger
sudo systemctl daemon-reload
fprintd-enroll
```
The build downloads `r16sf12w.exe` from Lenovo. The first time fprintd opens the
sensor, the driver pairs with it; the pairing data is kept in `/var/lib/tudor`.

### Known issues
- libfprint's overheating model applies its defaults (about 3 minutes of
  scanning, then 9 minutes of cooldown), because the module does not set
  `temp_hot_seconds`. A lock screen that waits for a finger for a long time can
  hit it: "Device disabled to prevent overheating". Restarting fprintd resets it.
- Rarely, a USB transfer fails at the start of a capture. Since the #68 fixes
  the host process is restarted and the next attempt works; the root cause is
  unknown.

### Credits
[Popax21](https://github.com/Popax21) for synaTudor; the 00da work in
[francescomcrtl/synaptics-00da-linux](https://github.com/francescomcrtl/synaptics-00da-linux)
and the analysis in issue #57; Dav Clark and zaxhs for the fixes from #68.

---

# Synaptics Tudor Driver Relinking Project
This project attempts to dynamically relink the driver of the Synaptics Tudor
family of fingerprint sensors at run time, allowing them to run and provide
their functionality on Linux-based x86-64 systems. It split off from the reverse
engineering branch after it hit multiple dead ends, and because it showed the
potential of quickly allowing for the creation of *something* which can at least
allow users to use the sensors installed in their hardware.

THIS PROJECT IS PROVIDED AS IS, WITHOUT WARRANTY OR LIABILITY OF ANY KIND, OR
FOR ANY RISKS OR SIDE EFFECTS WHICH MIGHT OCCUR FROM USAGE OF ANYTHING PROVIDED
AS PART OF THIS PROJECT, INCLUDING, BUT NOT LIMITED TO, BRICKED SENSORS,
CORRUPTED FIRMWARE, BYPASSES OF HOST SECURITY, AND VULNERABILITIES IN THE CODE.
USE AT YOUR OWN RISK.

**NOTE: The project should be fully functional right now, contrary to its earlier state. If there are any issues, please report them.**

## Structure
This project is split over multiple folders, all providing different parts of
the functionality:
- [libtudor](libtudor/README.md): Contains the common library code handling
  relinking and interfacing with the driver.
- [cli](cli/README.md): Contains a simple CLI wrapper for the relinked driver.
- [tudor-host](tudor-host/README.md): Contains the host application for
  libtudor, used by the libfprint module.
- [tudor-host-launcher](tudor-host-launcher/README.md): Contains the systemd
  service which launches the tudor host processes. This extra step is needed to
  bypass the strict fprintd sandboxing, which messes with the host's even
  stricter sandboxing.
- [libfprint-tod](libfprint-tod/README.md): Contains the libfprint module, to be
  loaded by the libfprint TOD fork.

## Building / Installation
The same build system used by libfprint, meson, is used for this project.
During the first build, the Windows driver is automatically downloaded and
extracted. `innoextract` has to be installed for this.
To build and install all contained parts, execute:
```sh
meson build
cd build
ninja
sudo ninja install
```
(for Arch Linux specifically, you might want to use `arch-meson` instead of `meson`)

For documentation about build options etc., see the individual parts.

For the libfprint module to be picked up and work, you'll need to have a
`libfprint-tod` fork of libfprint installed. Most Linux distributions have a
seperate package which you can install instead of the regular libfprint one
(e.g. Arch Linux: AUR `libfprint-tod-git`).

~~**NOTE:** Currently libfprint-tod has a bug which can cause fprintd to lock up.
It's recommended to use [this
fork](https://gitlab.freedesktop.org/Popax21/libfprint/-/tree/tod) for now, at least
until it's merged into the base repository.~~
The regular upstream libfprint-tod repository should work now
