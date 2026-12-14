<div align="center">

# PROJECT XPIDER
## Universal Hotspot & Tethering Fix

**`v1.0.1` • Open-Source Dynamic `netd` Patcher + WebUI (`arm64`)**

Fixes **"Connected, No Internet"** on Wi-Fi Hotspot and USB Tethering for **Android 15 / 16 / 17+ ROM ports** running on **older Linux kernels (`< 5.11`)**.

[![Release](https://img.shields.io/badge/Release-v1.0.1-blue?style=for-the-badge)](https://github.com/noirholm/Universal-Hotspot-Netd-Fix/releases)
[![Arch](https://img.shields.io/badge/Arch-arm64--v8a-orange?style=for-the-badge)](#)
[![License](https://img.shields.io/badge/Source-Open%20Source-success?style=for-the-badge)](#)

[Download Latest Release](https://github.com/noirholm/Universal-Hotspot-Netd-Fix/releases) • [The Problem](#what-is-the-problem) • [Why It Happens](#why-does-this-happen) • [How It Fixes It](#how-the-module-fixes-it) • [Installation](#easy-installation) • [Credit](#credit)

</div>

---

## What Is the Problem?

When porting a newer Android ROM (Android 15, 16, 17+, such as **HyperOS 4**, **ColorOS 17**, or newer AOSP builds) onto a device with an older kernel (such as **Linux 5.10** or **5.4**):
- Wi-Fi Hotspot turns on and your laptop/phone connects normally.
- USB Tethering connects and assigns an IP address.
- **However, connected devices show "No internet"** — websites fail to load even though the phone itself has working Wi-Fi or mobile data.

---

## Why Does This Happen?

When a device connects to your hotspot, Android gives it an IP address and tells it to send all website lookups (**DNS queries**) to the phone itself (on port `53`). Normally, Android's network daemon (`/system/bin/netd`) launches a small DNS/DHCP helper called **`dnsmasq`** to answer those requests.

On newer Android ports running on `< 5.11` kernels, **three things inside `/system/bin/netd` (`TetherController::startTethering`) stop `dnsmasq` from working**:

1. **Early Exit (Skips `dnsmasq`):** Newer Android `Tethering` uses a Java DHCP server (`enableLegacyDhcpServer = false`) and passes `usingLegacyDnsProxy = false` with empty DHCP ranges to `netd`. `netd` sees both are false/empty and exits early without ever starting `dnsmasq`.
2. **Disabled DNS Port (`--port=0`):** Even when forced past the early exit, `netd` appends `--port=0` when `usingLegacyDnsProxy` is false, which turns off DNS listening in `dnsmasq`.
3. **Kernel Incompatibility (`5.10` vs `5.11+`):** When spawning `dnsmasq`, `netd` passes `POSIX_SPAWN_CLOEXEC_DEFAULT` (`0x140`) to `posix_spawnattr_setflags()`. Newer Android Bionic `libc` implements this flag using `close_range(..., CLOSE_RANGE_CLOEXEC)` — a syscall flag added in **Linux 5.11**. On **Linux 5.10 and older**, the kernel rejects it with `EINVAL`, causing the child process to abort with exit code `127` **before `dnsmasq` ever starts**.

Because `dnsmasq` is not running on port `53`, every DNS lookup from connected devices fails, leaving them with **"No internet"**.

---

## How the Module Fixes It

Instead of shipping a single-ROM binary with hardcoded offsets, this module includes a tiny, open-source static **AArch64 ELF binary patcher** ([`src/netd_patcher.c`](src/netd_patcher.c)):

1. **Dynamic Binary Analysis:** On installation (or from the WebUI / Magisk Action), `netd_patcher` scans your ROM's `/system/bin/netd` for `TetherController::startTethering` using `.rodata` string anchors (`"Starting tethering services"`, `"Tethering already started"`, `"--port=0"`, and `"posix_spawnattr_setflags failed (%s)"`) and ELF `PT_LOAD` mappings.
2. **Applies 3 Safe Instruction Patches:**
   - **Always Start `dnsmasq`:** Rewrites the `usingLegacyDnsProxy` `TBNZ` early-exit branch to an unconditional `B`.
   - **Keep DNS Port 53 Open:** Rewrites the `--port=0` guard branch(es) to skip adding `--port=0`.
   - **Fix Kernel `5.10` `posix_spawn` Crash:** Clears the `POSIX_SPAWN_CLOEXEC_DEFAULT` (`0x100`) bit from `MOV w1, #0x140` -> `MOV w1, #0x40` (keeping `POSIX_SPAWN_USEVFORK`).
3. **Safe Backup & Rollback:** Backs up your stock `netd` to `backup/netd.orig` and aborts cleanly without touching anything if an unrecognized `netd` layout is encountered.
4. **WebUI + Magisk Action:** Includes a **KernelSU / APatch / MMRL WebUI** (`webroot/index.html`) and **`action.sh`** for Magisk to check kernel version, live `dnsmasq` / `:53` status, patch/restore `netd`, and reboot.

> [!NOTE]
> Verified on **HyperOS 4 (Android 16)** and **ColorOS 17** running on **Linux 5.10.226**.

---

## Which Variant Should You Download?

| Variant | Target Audience | Features |
| :--- | :--- | :--- |
| **`v1.0.1`** *(Standard)* | **Regular Users** | Flash and forget — auto-patches your current ROM's `netd` on install, includes WebUI & Magisk Action status/patch controls. |
| **`v1.0.1.dev`** *(Developer)* | **ROM Porters & Developers** | Everything in `v1.0.1`, **plus ROM Pack Export**: exports a ready-to-implant ZIP (`/sdcard/Download/Xpider_Netd_ROM_Pack.zip`) containing your device's patched `netd` binary and `ROM_IMPLANT_GUIDE.txt` (exact SAR/legacy ROM paths, `0755`, `0:2000`, `u:object_r:netd_exec:s0`, and detected patch offsets). Trigger export via the **Export for ROM (.zip)** button in WebUI or by tapping **Action** in Magisk. |

---

## Easy Installation

1. Download **`Universal_Hotspot_Netd_Fix_v1.0.1_Nholm.zip`** (or **`v1.0.1.dev`** for ROM developers) from the [Releases](https://github.com/noirholm/Universal-Hotspot-Netd-Fix/releases) page.
2. Open **Magisk** / **KernelSU** / **APatch** -> **Modules** -> **Install from storage**.
3. Select the ZIP and flash it.
   - The installer automatically inspects `/system/bin/netd`, backs it up, and patches it dynamically.
4. **Reboot** your device.
5. Turn on **Wi-Fi Hotspot** or **USB Tethering** — internet sharing will now work natively.

### Using WebUI / Magisk Action
- **KernelSU / APatch / MMRL:** Tap the **WebUI** button on the module card to view live `netd` status, `dnsmasq` / port `53` state, **Auto-Patch**, **Restore Stock**, or **Reboot**.
- **Magisk:** Tap the **Action** button on the module card to run live diagnostics (and auto-patch if needed, or launch **KsuWebUI** if installed).

---

## Building from Source

The patcher is written in standard C ([`src/netd_patcher.c`](src/netd_patcher.c)) with zero external dependencies and can be compiled into a static AArch64 binary using Zig:

```sh
zig cc -target aarch64-linux-musl -static -Os -s src/netd_patcher.c -o bin/arm64/netd_patcher
```

---

## Credit

- **[@noirholm](https://github.com/noirholm)** — Discovery, reverse-engineering, universal `netd_patcher` implementation, WebUI, and module packaging (**Project Xpider**).
