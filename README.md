# RamBai

Ultra-light native Win32 C++20 RAM cleaner for Windows 10 and Windows 11 (x64). Frameless Dark Mica UI with zero external frameworks, direct NT kernel page-list telemetry, game-safe Standby cleaning, fullscreen-aware auto-clean, embedded auto-updater, and headless CLI switches.

## Features

- **Dark Mica Native UI:** Frameless Windows 11 Dark Mica backdrop (`DWMWA_SYSTEMBACKDROP_TYPE`), rounded translucent cards, radial RAM ring gauge, embedded vector logo, Fluent toggle switches, and clean dark fallback on Windows 10.
- **Kernel Page-List Telemetry:** Reads `SystemMemoryListInformation` and `SystemFileCacheInformationEx` directly from `ntdll.dll` for live Active, Modified, Standby, Free/Zeroed, and File Cache metrics.
- **Safe Clean (Game-Friendly):** Purges Standby memory and runs Physical Page Combining without evicting active application working sets.
- **Deep Clean:** Selectable cleanup for Working Sets, System File Cache, Modified Page List, Standby Page List, Physical Page Combining, and Registry Cache.
- **Smart Auto-Clean:** Triggers on high RAM % or Standby buildup with low Free memory, cooldown hysteresis, and automatic fullscreen pause.
- **High-Visibility Tray Icon:** Anti-aliased, oversized bold percentage badge in the system tray with dynamic status coloring.
- **Built-In Auto-Updater:** Checks GitHub Releases over WinHTTP, verifies PE structure and SHA-256 against `SHA256SUMS.txt`, swaps the binary atomically, and relaunches.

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
