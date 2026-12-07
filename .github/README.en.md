# Foundation Sunshine (Lumen Web Play Port)

[![Latest Release](https://img.shields.io/github/v/release/trimbit/foundation-sunshine?include_prereleases&sort=date)](https://github.com/trimbit/foundation-sunshine/releases)
[![Auto Sync](https://img.shields.io/github/actions/workflow/status/trimbit/foundation-sunshine/lumen-auto-sync.yml?label=Auto%20Sync)](https://github.com/trimbit/foundation-sunshine/actions/workflows/lumen-auto-sync.yml)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](../LICENSE)

[简体中文](README.md) | **English** | [Upstream Foundation Sunshine Docs](../docs/readme/README.en.md)

## What Is This

This repository maintains a Windows port branch (`lumen-main`) on top of [AlkaidLab/foundation-sunshine](https://github.com/AlkaidLab/foundation-sunshine), automatically rebased onto upstream releases.

It ports the built-in **WebRTC browser client (`/play`)** and **sandboxed file transfer (`/api/files/*`)** modules from the Apple Silicon macOS host [trimbit/lumen](https://github.com/trimbit/lumen) onto Windows. The two repositories are separate servers with different upstreams; this fork preserves all upstream Foundation Sunshine features—including the desktop control panel, NVENC / AMF / QSV encoding, Zako virtual display, dynamic HDR, DualSense support, and RTX/DLSS adapters (see [upstream docs](../docs/readme/README.en.md)).

---

## What This Fork Adds

- **Built-in browser client (`/play`)**: Stream over WebRTC at `https://<windows-ip>:47990/play` from any modern browser with zero client install. Supports AV1 / H.265 / H.264 (up to 500 Mbps), display fit modes, scene presets, customizable on-screen buttons, clipboard sync, Windows host quick actions, PWA fullscreen, and self-hosted STUN/TURN (including Coturn HMAC-SHA1 ephemeral credentials).
- **Sandboxed file transfer (`/api/files/*`)**: Upload and download host files directly inside `/play`; defaults to `~/Downloads/Lumen` with optional user-home browsing guarded by a sensitive-path filter.
- **Audio silence gating & hardening**: Ports FEC-aligned silence gating, clipboard blob MIME/XSS hardening, and WebRTC concurrent-session limits.
- **Lightweight overlay patch & automated releases**: Automatically rebases onto new upstream releases and publishes a small reversible overlay patch (`Patch-x64.zip`) alongside full `WindowsInstaller.exe` and `Portable-x64.zip` packages.

---

## How to Use

> **Networking**: Self-hosted only with no relay servers. Connect directly on LAN, or handle remote networking yourself (e.g., Tailscale, ZeroTier, EasyTier, WireGuard, or self-hosted STUN/TURN).

### Option 1: Overlay Patch (Recommended for Existing Foundation Sunshine Users)

Contains only the patched `sunshine.exe`, `/play` web assets, and one-click scripts—no driver or GUI reinstall required, and fully reversible:

1. Download `Sunshine-Lumen.*.Patch-x64.zip` from this repo's [Releases](https://github.com/trimbit/foundation-sunshine/releases) and extract it.
2. Double-click **`install-patch.bat`** (auto-elevates via UAC, stops `SunshineService`, backs up your original `sunshine.exe`, applies the patch, and restarts the service).
   - For Portable installs, drag your Sunshine folder onto `install-patch.bat` or enter the path when prompted.
3. **One-click revert to pure upstream**: Double-click `uninstall-patch.bat` (or `uninstall-lumen-patch.bat` saved inside your Sunshine install directory). Your `sunshine.conf`, app library, and Moonlight client pairings remain untouched.

### Option 2: Full Installer / Portable Zip (New Installs or Full Upgrades)

- **Installer**: Download and run `Sunshine-Lumen.*.WindowsInstaller.exe` from [Releases](https://github.com/trimbit/foundation-sunshine/releases). It shares the same Inno Setup `AppId` as upstream Foundation Sunshine, so running it over either upstream or an older Lumen build upgrades in place while preserving config and pairings. Uninstall via Windows **Settings → Apps**, or run upstream's installer to switch back.
- **Portable**: Extract `Sunshine-Lumen.*.Portable-x64.zip` and run directly (`uninstall_portable.bat` is included).

### Connect & Recommended Clients

- **Built-in web client (zero install)**: Open `https://<windows-ip>:47990/play` in a browser on the client device, accept the self-signed HTTPS certificate warning on first visit, and sign in with your Sunshine admin credentials.
- **Moonlight clients**: Pair and configure as described in the [upstream docs](../docs/readme/README.en.md). Recommended clients:
  - **iOS / iPadOS / tvOS**: [VoidLink](https://github.com/The-Fried-Fish/VoidLink-previously-moonlight-zwm)
  - **Android / Desktop (enhanced)**: [Moonlight V+](https://github.com/qiin2333/moonlight-vplus)
  - **Cross-platform**: [Official Moonlight](https://moonlight-stream.org/)

### Added `sunshine.conf` Options

| Option | Default | Description |
|--------|---------|-------------|
| `web_file_transfer_dir` | `~/Downloads/Lumen` | Default sandbox root for `/play` file transfer |
| `web_files_allow_home` | `disabled` | Set to `enabled` to allow browsing the user home directory (with sensitive-path filtering) |

WebRTC STUN / TURN and custom TLS certificate configuration follows [trimbit/lumen's WebRTC guide](https://github.com/trimbit/lumen/blob/main/docs/webrtc-public-direct.md).

---

## Notes

- **Network security**: Port `:47990` serves `/play`, admin APIs, and file transfer. Keep it on LAN or VPN rather than exposing it directly to the public internet.
- **Patch version match**: When using `Patch-x64.zip`, match the patch tag to your installed upstream Foundation Sunshine version (the script checks and warns on mismatch); across major upstream updates, prefer running the full `WindowsInstaller.exe`.
- **Issue routing**: Report upstream Foundation Sunshine bugs (encoding, virtual display, HDR, DualSense, desktop panel) at [AlkaidLab/foundation-sunshine/issues](https://github.com/AlkaidLab/foundation-sunshine/issues). Open issues here only for `/play`, file transfer, the overlay patcher, or this fork's automated builds.
- **License & credits**: Licensed under [GPL-3.0](../LICENSE). Core Windows host functionality is credited to [AlkaidLab/foundation-sunshine](https://github.com/AlkaidLab/foundation-sunshine) and [LizardByte/Sunshine](https://github.com/LizardByte/Sunshine).
