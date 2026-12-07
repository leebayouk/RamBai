<div align="center">

# RamBai

**Ultra-light native Windows RAM cleaner and memory optimization utility**

[![Release](https://img.shields.io/github/v/release/leebayouk/RamBai?style=flat-square&color=4498FF)](https://github.com/leebayouk/RamBai/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20(x64)-0078D6?style=flat-square)](https://github.com/leebayouk/RamBai)
[![Language](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square)](https://github.com/leebayouk/RamBai)
[![License](https://img.shields.io/github/license/leebayouk/RamBai?style=flat-square&color=46D68E)](LICENSE)

<br />

<img src="docs/screenshots/rambai-preview.png" alt="RamBai Dashboard and Settings" width="100%" />

</div>

---

## About

**RamBai** is a native C++20 Win32 utility built for Windows 10 and Windows 11 (x64) that keeps memory responsive without background bloat. It renders directly with Direct2D and DirectWrite over a Windows 11 Dark Mica backdrop, reads live kernel page lists from `ntdll.dll`, and idles with zero unnecessary polling when minimized to the system tray.

Created by **leebayouk** and **Gemini**.

---

## Features

- **Dark Mica UI with Live Telemetry:** Frameless Windows 11 Dark Mica window (with dark fallback on Windows 10), live Windows accent synchronization, radial memory gauge, 60-second load sparkline, segmented kernel memory bar, and session/lifetime reclaimed counters.
- **Direct NT Kernel Page-List Metrics:** Queries `SystemMemoryListInformation` and `SystemFileCacheInformationEx` directly from `ntdll.dll` for live Active, Modified, Standby, Free/Zeroed, and System File Cache usage.
- **Safe Clean and Deep Clean:** Safe Clean purges the Standby Page List (with optional Low-Priority Standby mode) and combines duplicate physical pages without evicting active working sets. Deep Clean adds selectable Working Sets, System File Cache, Modified Page List, and Registry Cache passes.
- **Top Memory Processes and Foreground Protection:** Lists the top memory-consuming processes on the Dashboard with one-click **Trim** and **Protect** buttons, plus **Auto-Protect Foreground App** so your active game or recorder is skipped during Deep Clean working-set trimming.
- **Smart Auto-Clean and UAC-Free Startup:** Triggers on configurable memory load or Standby buildup thresholds with cooldown hysteresis, **Pause in Fullscreen** detection, interactive Global Shortcut capture (default `Control + Alt + R`), configurable **Minimize to Tray on Close**, and elevated Windows Task Scheduler logon startup (`--minimized` with no UAC prompt).
- **Dynamic System Tray Icon:** DirectWrite percentage tile with threshold-synced warning and critical coloring, detailed Active/Standby/Free hover tooltip, and middle-click instant Safe Clean.
- **Built-In Auto-Updater:** Checks GitHub Releases over WinHTTP, validates PE headers and SHA-256 checksums against `SHA256SUMS.txt`, swaps the binary atomically, and relaunches.

---

## CLI Usage

```cmd
RamBai.exe --clean-standby   # Purge Standby Page List only
RamBai.exe --clean-safe      # Purge Standby Page List + Combine Physical Pages
RamBai.exe --clean-deep      # Run all enabled Deep Clean targets from RamBai.ini
RamBai.exe --minimized       # Launch directly to the system tray
```

---

## Build from Source

Requires CMake 3.24+ and MSVC (x64).

```powershell
cmake -B build -A x64
cmake --build build --config Release --parallel
```

---

## License

MIT License. See [LICENSE](LICENSE) for details.
