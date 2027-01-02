<div align="center">

# RamBai

**Lightweight, native C++20 Windows memory cleaner with live kernel telemetry, game-friendly cleaning, smart auto-clean, and an optional Snow Theme.**

![Windows 10 / 11 x64](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-0078D4?style=flat-square&logo=windows&logoColor=white)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white)
![Direct2D](https://img.shields.io/badge/UI-Win32%20%2F%20Direct2D-74D2F6?style=flat-square)
![Latest Release](https://img.shields.io/github/v/release/leebayouk/RamBai?style=flat-square&color=46D68E&label=release)

<br />

<img src="docs/preview.png" alt="RamBai Interface Preview" width="880" />

</div>

---

## Overview

RamBai is a compact, portable Windows utility that reads kernel memory page lists directly from `ntdll.dll` and clears reclaimed memory without bloat, installers, or background runtimes. Built with native Win32, Direct2D, DirectWrite, and Windows 11 Dark Mica, it idles near zero CPU while keeping a DPI-sharp RAM usage badge in the system tray.

## Key Features

* **Live Kernel Telemetry** - Displays real-time physical memory load, Active / Modified (violet) / Standby / Free breakdowns, and top memory-consuming processes via a single `NtQuerySystemInformation(SystemProcessInformation)` syscall with `EnumProcesses` fallback.
* **Safe Clean (Game-Friendly)** - Purges the Standby Page List (optionally low-priority only) and combines duplicate physical pages without evicting active application working sets.
* **Deep Clean (Parallel & Async)** - Trims process working sets in chunked parallel worker threads (respecting excluded apps and optional foreground app protection), flushes modified pages, and clears system file and registry caches without freezing the UI.
* **Per-Process Trimming** - Trim any of the top 3 processes directly from the dashboard. Hovering or pressing a `Trim` button locks the list so rows do not shift under your cursor.
* **Smart Auto-Clean** - Trigger automatic Safe or Deep cleans when RAM load crosses a percentage threshold or when high standby memory starves free RAM, with configurable cooldown and automatic pause during fullscreen games or apps.
* **Dynamic System Tray Badge** - Renders live RAM percentage with color-coded load states (green, amber, red) on cached Direct2D/GDI surfaces scaled for your monitor DPI.
* **Minimalist Split-Header UI & Snow Theme** - Compact `480 x 560` borderless window with exact DPI scaling, delayed icon tooltips, press-and-hold threshold steppers, EcoQoS + 2s coalesced tray hibernation (releases D2D/backbuffer surfaces when hidden), Windows accent sync, and an optional falling Snow Theme.
* **Hardened Auto-Updater & Atomic Config** - HTTPS-only TLS 1.2/1.3 WinHTTP checks (with compressed API responses) against GitHub Releases, PE header and `SHA256SUMS.txt` verification, lock-retry swaps with rollback protection, and atomic UTF-16 LE `RamBai.ini` writes.

## Keyboard Shortcuts & Tray Controls

| Input | Action |
| :--- | :--- |
| `Control + Alt + R` *(default)* | Global Safe Clean shortcut (customizable in Settings, `MOD_NOREPEAT`) |
| `Ctrl + 1` | Run Safe Clean |
| `Ctrl + 2` | Run Deep Clean |
| `Ctrl + ,` | Toggle Settings view |
| `F5` | Refresh telemetry immediately |
| `Esc` | Return to Dashboard, cancel hotkey capture, or hide to tray |
| Tray Left-Click | Show or hide RamBai window |
| Tray Middle-Click | Quick Safe Clean |
| Tray Right-Click | Context menu (Safe/Deep Clean, Auto-Clean, Low-Priority Standby, Settings, Updates, INI, Exit) |

## Command-Line Flags

RamBai can run headless memory cleans for scripts or scheduled tasks:

| Flag | Description |
| :--- | :--- |
| `--clean-standby` | Purge the Standby Page List (respects `LowPriorityStandbyOnly`) and exit |
| `--clean-safe` | Run the Safe Clean preset (Standby List + Combine Pages) and exit |
| `--clean-deep` | Run Deep Clean using the targets saved in `RamBai.ini` and exit |
| `--minimized` | Launch directly to the system tray (used by the optional startup task) |
| `--cleanup-old <pid>` | Internal updater flag: waits for the previous PID and cleans leftover `.old` / `.new` files |

Headless clean commands return exit code `0` when all attempted steps succeed and `2` if any step fails.

## Configuration (`RamBai.ini`)

RamBai stores settings atomically in `RamBai.ini` next to `RamBai.exe`. You can edit most options from the Settings view or click **Open RamBai.ini**.

| Section | Key | Default | Range / Notes |
| :--- | :--- | :--- | :--- |
| `[Clean]` | `WorkingSets` | `1` | Include working sets in Deep Clean |
| `[Clean]` | `SystemFileCache` | `1` | Trim system file cache in Deep Clean |
| `[Clean]` | `ModifiedList` | `1` | Flush modified page list in Deep Clean |
| `[Clean]` | `StandbyList` | `1` | Purge standby page list in Deep Clean |
| `[Clean]` | `LowPriorityStandbyOnly` | `0` | Only purge low-priority standby pages |
| `[Clean]` | `CombinePages` | `1` | Combine identical physical memory pages |
| `[Clean]` | `RegistryCache` | `1` | Reconcile/flush registry cache in Deep Clean |
| `[Clean]` | `AutoProtectForeground` | `1` | Skip the active foreground app during filtered Deep Clean |
| `[Clean]` | `ExcludedProcesses` | *(empty)* | Comma-separated executable names (e.g. `game.exe,obs64.exe`) |
| `[Auto]` | `Enabled` | `0` | Enable Smart Auto-Clean |
| `[Auto]` | `SafeCleanOnly` | `1` | Use Safe Clean preset for automatic triggers |
| `[Auto]` | `PauseInFullscreen` | `1` | Pause Auto-Clean while a fullscreen app or game is active |
| `[Auto]` | `RamPercentThreshold` | `85` | `50`–`99` (%) |
| `[Auto]` | `StandbyMbThreshold` | `2048` | `256`–`65536` (MB) |
| `[Auto]` | `FreeMbFloor` | `1024` | `128`–`32768` (MB) |
| `[Auto]` | `CooldownSeconds` | `120` | `15`–`3600` (seconds) |
| `[General]` | `StartMinimized` | `0` | Start hidden in the system tray |
| `[General]` | `MinimizeOnClose` | `1` | Hide to tray when clicking the Close button |
| `[General]` | `SyncWindowsAccent` | `0` | Match UI accent color to Windows DWM colorization |
| `[General]` | `HotkeyModifiers` | `3` | Win32 modifier flags (`MOD_CONTROL \| MOD_ALT`) |
| `[General]` | `HotkeyVK` | `82` | Virtual-key code (`'R'`) |
| `[UI]` | `SnowTheme` | `1` | Enable winter tint and lightweight falling snow |
| `[Updates]` | `AutoCheck` | `1` | Check GitHub Releases silently on launch |
| `[Updates]` | `Repo` | `leebayouk/RamBai` | Valid `owner/repo` slug for release checks |
| `[Stats]` | `LifetimeReclaimedBytes` | `0` | Cumulative reclaimed memory across sessions |
| `[Stats]` | `LifetimeCleanCount` | `0` | Cumulative clean and trim actions |

## Download & Run

1. Grab the latest `RamBai.exe` (and optional `SHA256SUMS.txt`) from the [Releases page](https://github.com/leebayouk/RamBai/releases/latest).
2. Place `RamBai.exe` in its own writable folder so `RamBai.ini` and in-app updates can be stored beside it.
3. Launch `RamBai.exe` as Administrator so Windows grants the kernel memory privileges required for standby/modified list purging and working-set trimming (`SeProfileSingleProcessPrivilege`, `SeIncreaseQuotaPrivilege`, and `SeDebugPrivilege`).

Without elevation, RamBai still runs in **Limited** mode (indicated in the header badge), though privileged kernel memory commands will fail or be unavailable.

## Build from Source

**Requirements:** Windows 10 or Windows 11 (x64), CMake `>= 3.24`, and MSVC with C++20 support.

```powershell
cmake -B build -A x64
cmake --build build --config Release --parallel
```

The Release binary is generated at `build\Release\RamBai.exe` with `/W4 /permissive- /O2 /GL /LTCG /OPT:REF /OPT:ICF`.

## Credits

Created by **leebayouk** and **Gemini**.
