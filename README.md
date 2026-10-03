# SSDWarden

SSDWarden is a narrow, offline Windows/WinPE x64 utility for inspecting SATA SSDs and NVMe SSDs. The current milestone is a **read-only MVP** with a compile-time Safe/Test Mode.

The complete product requirements are in [`SSD_TOOL_SPEC.md`](SSD_TOOL_SPEC.md). Implementation status, safety boundaries, and the next safe development step are tracked in [`DEVELOPMENT.md`](DEVELOPMENT.md).
Low-level read decisions are recorded in [`docs/PROTOCOL_NOTES.md`](docs/PROTOCOL_NOTES.md), and the VM smoke-test checklist is in [`docs/VMWARE_TEST_PLAN.md`](docs/VMWARE_TEST_PLAN.md).

## Current safety boundary

- No destructive ATA or NVMe command is present in the source tree.
- `SSDW_SAFE_TEST_MODE=1` is defined for the application target.
- The erase-area button only records a proposed operation in the log.
- Unsupported, ambiguous, removable, USB, HDD, RAID, and other out-of-scope devices are never promoted to an erase-capable target.
- The application does not contain HTTP, update, download, or web-scraping code.

## Build prerequisites

- Windows 10 or 11 x64
- Visual Studio 2022 Build Tools with the Desktop C++ workload
- Windows 10/11 SDK
- CMake 3.24 or newer

Build from an x64 Native Tools command prompt:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The executable is produced under `build/Release/SSDWarden.exe`. It requests administrator elevation through its manifest. The local endurance database is copied to `data/endurance.db` beside the executable.

For a compile/test cross-check from Ubuntu WSL with MinGW-w64:

```bash
cmake -S . -B build-mingw -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64-x64.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw
ctest --test-dir build-mingw --output-on-failure
```

MinGW is useful for compile-time validation and producing a Windows x64 executable. The final release must still be rebuilt with MSVC/Windows SDK and exercised on Windows/WinPE because storage header coverage and driver behavior can differ.

The build also produces `ssdw_controller_probe.exe`, a developer-only headless probe. Run it from an elevated terminal to exercise the same read-only controller backend and print a short result. It has no erase command path.

```powershell
.\build-mingw\ssdw_controller_probe.exe
```

The probe reports ATA Security state (`enabled`, `locked`, `frozen`, attempt counter) and NVMe namespace/format scope plus the Sanitize Status log when the controller advertises Sanitize support. If Windows denies administrator access, the probe exits before opening a physical disk.

## Database tooling

The runtime application only reads the generated local database. It never accesses the network.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/endurance-db/validate-db.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/endurance-db/build-db.ps1
```

Only values backed by a recorded manufacturer source belong in `tools/endurance-db/sources/models.json`. An empty database is valid and causes the UI to show `Unknown` rather than guess endurance.
