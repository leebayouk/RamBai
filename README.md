# RamBai

Ultra-light native Win32 C++20 RAM cleaner for Windows 10 and Windows 11 (x64). Built with Direct2D and DirectWrite over Windows 11 Dark Mica, direct NT kernel page-list telemetry, game-safe Standby cleaning, per-process working-set protection and trimming, UAC-free Windows startup integration, fullscreen-aware auto-clean, built-in Settings and About views, embedded auto-updater, and headless CLI switches.

Created by **leebayouk** and **Gemini**.

## Features

- **Sharp Direct2D + DirectWrite Dark Mica UI:** Frameless Windows 11 Dark Mica backdrop (`DWMWA_SYSTEMBACKDROP_TYPE`), live Windows accent color synchronization, radial memory ring gauge, 60-second memory load sparkline, session and lifetime reclaimed memory counters, and clean dark fallback on Windows 10.
- **Kernel Page-List Telemetry:** Reads `SystemMemoryListInformation` and `SystemFileCacheInformationEx` directly from `ntdll.dll` for live Active Memory, Modified Memory, Standby Memory, Free and Zeroed Memory, and System File Cache metrics.
- **Top Memory Processes & Foreground Protection:** Displays the top memory-consuming processes on the Dashboard with one-click **Trim** and **Protect** buttons, plus automatic foreground application protection so active games or recorders are skipped during Deep Clean working-set passes.
- **Safe Clean & Deep Clean:** Safe Clean purges Standby memory (with optional Low-Priority Standby mode) and combines duplicate physical pages without evicting active working sets. Deep Clean adds selectable Working Sets, System File Cache, Modified Page List, and Registry Cache cleanup.
- **Smart Auto-Clean & In-App Settings:** Triggers on configurable memory load or Standby buildup thresholds with cooldown hysteresis, fullscreen pause, elevated Windows Task Scheduler logon startup (`--minimized` without UAC prompts), and interactive Global Shortcut recording.
- **High-Visibility Tray Icon:** DirectWrite anti-aliased bold percentage tile in the system tray with threshold-synced warning/critical coloring, detailed Active/Standby/Free hover tooltip, configurable Minimize to Tray on Close behavior, and middle-click instant Safe Clean.
- **Built-In Auto-Updater:** Checks GitHub Releases over WinHTTP, verifies Windows executable headers and SHA-256 against `SHA256SUMS.txt`, swaps the binary atomically, and relaunches.

## CLI Usage

```cmd
RamBai.exe --clean-standby   # Purge Standby Page List only
RamBai.exe --clean-safe      # Purge Standby Page List + Combine Physical Pages
RamBai.exe --clean-deep      # Run all enabled Deep Clean targets from RamBai.ini
RamBai.exe --minimized       # Launch directly to the system tray
```

## Build from Source

```cmd
cmake -B build -A x64
cmake --build build --config Release
```

## License

MIT License. See [LICENSE](LICENSE).
