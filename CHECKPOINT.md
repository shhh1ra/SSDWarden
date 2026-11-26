# Current checkpoint — 2026-11-26

Latest update: version 0.3.2 adds comprehensive diagnostic logging on pressing the Erase button (UI state, dialog actions, OS/WinPE build, target validation diffs, volume/partition mapping trace, volume lock/dismount codes, ATA/NVMe wire command registers and completion logs, never logging secrets or user sectors) and enables read-only access + Linear Read on unsupported physical disks (USB, HDD, removable, RAID, virtual) while keeping hardware erase strictly blocked on them.

# Previous checkpoint — 2026-10-16 (Europe/Astrakhan)

Latest fix: version 0.3.1 addresses unsupported volume mapping in WinPE with verified RAM/optical classification and a basic-partition/device/physical-layout cross-check. Offline Ubuntu/EFI is not a new system-disk veto. Unresolved/spanned mappings and mandatory lock/dismount protections remain. The screenshot establishes a preflight failure, not a failed hardware command; the exact old failing volume is unknown. New logs include phase, GUID and Win32 code. See `docs/WINPE_VOLUME_MAPPING.md`; repeat validation on the user's real WinPE/SSD remains pending.

0.3.1 validation: Release x64 working (`build-portable`, erase ON) and independent Safe/Test (`build-safe-check`, OFF) builds succeeded without warnings. All eight suites passed in each, including the new volume-mapping regressions and no-dispatch preflight refusal test. Packaged `dist/SSDWarden-0.3.1-win64.zip` with SHA256; verified its seven expected files, EXE/database hashes and version/mode markers. The previous 0.3.0 archive is retained. No physical disk command was run during this fix.

Latest user changes: summary cards after Health now show Host Writes, Power-on Days (hours / 24) and source-labelled media/data errors. Fresh configurations default to working mode (`SSDW_ENABLE_ERASE=ON`) by explicit user request; Safe/Test remains available with OFF and existing caches retain their value. Portable packaging is documented in `docs/PORTABLE.md` and uses `tools/package-portable.ps1`.

Portable validation: clean Release configuration `build-portable` selected erase ON without an explicit option. All seven suites passed there and in the OFF configuration before the existing `build-mingw` path was explicitly switched to ON for the user. The package script correctly rejected an OFF cache. DLL inspection found only built-in Windows libraries (ADVAPI32, COMCTL32, GDI32, KERNEL32, msvcrt, USER32). Artifact: `dist/SSDWarden-0.3.0-win64.zip`, with a SHA256 sidecar; packaged EXE/database hashes and the six-file ZIP contents were checked. No physical disk test or erase was executed. Visual/DPI validation remains pending.

The UI has been refreshed with modern fonts/palette, disk/health cards, readable full report, updated Linear Read chart/statistics/progress, shared erase-dialog styling and DPI/layout support. Storage backends and operation gates were preserved. A separate `ssdw_ui_preview` target uses fake devices only. Interactive visual/DPI checks remain pending because the Computer Use helper failed during sandbox setup twice. See `docs/UI_REFRESH.md` for preview instructions and verification scope.

UI refresh validation: both MinGW x64 configurations and their preview executables built without warnings; all seven existing offline suites passed in each configuration. The Common Controls v6/elevation manifests were checked in the generated EXE files. No physical benchmark or erase was launched.

Project-wide review/refactoring completed: disk-details formatting extracted from the window, storage-descriptor parsing shared across diagnostics/Linear Read, CMake configuration consolidated, database failure handling and logger lifecycle/health reporting tightened. See `DEVELOPMENT.md` for scope. Hardware command construction/submission in `EraseEngine.cpp` is unchanged from the pre-refactoring checkpoint.

Refactoring validation: both x64 MinGW builds (`build-mingw`, erase OFF; `build-erase`, erase ON) completed without compiler warnings. All seven Windows-hosted suites passed in each build: core/parser/database, erase policy/wire format, fake erase workflow, Safe/Test gate, Linear Read planning/statistics/cancellation, generated-file read-only I/O, and synthetic storage-descriptor parsing. The empty production database source and synthetic one-record database build also passed validation; the production database was not overwritten. Physical devices were not opened by these checks.

Erase is oriented toward full hardware clearing for reuse and possible recovery of degraded performance. Block Erase is the first recommendation; ATA Security / NVMe Format SES=1 precede a remaining hardware overwrite option. Crypto sanitize is manual only and is not presented as proof of refreshed media/FTL state. Erase completion and performance recovery are separate outcomes. See the primary service scenario in `docs/HARDWARE_ERASE.md`.

Version 0.3.0 additionally implements Disk Benchmark / Linear Read on `PhysicalDriveN` without a drive letter/filesystem. It uses read-only uncached overlapped I/O, exact full-disk sequential coverage, aligned buffers, real throughput statistics/graph and cancellation. The read benchmark is available in both builds and excludes concurrent erase. Sector contents are transient, wiped and never logged. Pure scan tests and a generated-file Windows I/O integration test cover this module; physical-disk/UI/MSVC validation remains pending. See `docs/LINEAR_READ.md`.

Hardware erase source is implemented behind `SSDW_ENABLE_ERASE=ON`, now the default for fresh configurations and the portable package; explicit OFF builds retain Safe/Test Mode. ATA Sanitize, standard/enhanced Security Erase, NVMe Sanitize and WinPE Format are connected to explicit target/method confirmation, identity rechecks, system-volume protection, held volume locks and asynchronous GUI execution.

Software validation covers parser/matcher tests, erase policy/wire encodings, fake-device workflow tests and an independent Safe/Test gate. The workflow test does not link real device access. No destructive command has been run against attached hardware during development.

Still unverified: MSVC/Windows SDK build, GUI/high-DPI smoke test, actual Windows/WinPE storage-driver behavior, real SATA/NVMe erase and interrupted-password recovery on disposable hardware. This is an implementation checkpoint, not a hardware-validated release. See `docs/HARDWARE_ERASE.md`.

# Historical checkpoint — read-only MVP source (2026-10-03)

Checkpoint date: 2026-10-03 (Europe/Astrakhan)

## Completed source work

- x64-only CMake project and administrator manifest
- compact Win32 disk-list/details UI
- physical-drive enumeration with bus/removable/device-number checks
- SATA SSD classification without model-name heuristics
- ATA IDENTIFY, SMART READ DATA, SMART thresholds, and SMART overall-status reads
- ATA Security-state decoding (supported/enabled/locked/frozen/count-expired/security level)
- NVMe Identify Controller, best-effort Identify Namespace, and SMART/Health log reads
- NVMe Format NVM scope decoding and read-only Sanitize Status log parsing
- conservative ATA/NVMe erase-capability parsing and recommendation display
- headless `ssdw_controller_probe.exe` using the same read-only backend as the GUI
- dependency-free UTF-8 metadata-only logger
- offline endurance database, source validator, builder, exact/alias matcher, and provenance fields
- parser/matcher test vectors, including unknown and ambiguous endurance matches
- VMware read-only smoke-test plan

## Checks completed on this host

- Empty production source database validated successfully.
- Empty production runtime database built successfully.
- Synthetic one-record fixture validated and built into a 16-field runtime record.
- Source scan found no destructive command construction/plumbing.
- Source scan found no runtime network API or URL.
- WSL 2 Ubuntu 26.04 is installed; CMake/Ninja/MinGW-w64 x64 toolchain is available.
- Static Windows x64 GUI, controller probe, and test executables compiled successfully.
- `ssdw_tests.exe` executed on Windows and all core tests passed.
- A non-elevated controller-probe launch stopped before disk access as designed.

## Deliberately not claimed

This host still has no exposed MSVC/Windows SDK build environment. Therefore:

- a release-equivalent MSVC build is not yet verified;
- the GUI has not been interactively smoke-tested;
- the IOCTL paths have not completed against a real Windows disk because an administrator token was unavailable;
- VMware and real-hardware validation remain pending;
- no destructive stage has started.

## Safety state

No ATA Sanitize, ATA Security Erase, NVMe Sanitize, or NVMe Format command builder/submission exists. The only ATA command-register assignments are IDENTIFY and SMART read/status requests. The NVMe backend only uses `IOCTL_STORAGE_QUERY_PROPERTY`. The GUI test-mode button logs a proposed method and explicitly sends nothing.

## Next safe step

1. From an administrator PowerShell, run `build-mingw\ssdw_controller_probe.exe` and archive its metadata-only log.
2. Install or expose Visual Studio 2022 Build Tools, Desktop C++ workload, Windows SDK, and CMake on the Windows host.
3. Configure `Release|x64`, build, and run `ctest`.
4. Run the VMware cases in `docs/VMWARE_TEST_PLAN.md`.
5. Validate read-only reporting on dedicated real SATA and NVMe SSDs.

Do not begin destructive backend work until all of the above is stable and the ATA/NVMe command behavior is separately reviewed.
