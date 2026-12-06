# RamBai

Ultra-light native Win32 C++20 RAM cleaner for Windows 10 and Windows 11 (x64). Built with Direct2D and DirectWrite over Windows 11 Dark Mica, direct NT kernel page-list telemetry, game-safe Standby cleaning, fullscreen-aware auto-clean, built-in About view, embedded auto-updater, and headless CLI switches.

Created by **leebayouk** and **Gemini**.

## Features

- **Sharp Direct2D + DirectWrite Dark Mica UI:** Frameless Windows 11 Dark Mica backdrop (`DWMWA_SYSTEMBACKDROP_TYPE`), high-contrast translucent cards, radial memory ring gauge, large clickable in-app logo with an interactive About and Architecture view, and clean dark fallback on Windows 10.
- **Kernel Page-List Telemetry:** Reads `SystemMemoryListInformation` and `SystemFileCacheInformationEx` directly from `ntdll.dll` for live Active Memory, Modified Memory, Standby Memory, Free and Zeroed Memory, and System File Cache metrics.
- **Safe Clean (Game-Friendly):** Purges Standby memory and runs Physical Page Combining without evicting active application working sets.
- **Deep Clean (Selected Targets):** Selectable cleanup for Working Sets, System File Cache, Modified Page List, Standby Page List, Physical Page Combining, and Registry Cache.
- **Smart Auto-Clean:** Triggers on high memory load or Standby buildup with low Free memory, cooldown hysteresis, and automatic fullscreen pause.
- **High-Visibility Tray Icon:** DirectWrite anti-aliased bold percentage tile in the system tray with dynamic status coloring.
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
