# Development log

## Diagnostic erase logging and read-only unsupported disks · 0.3.2 — 2026-11-26

Added end-to-end diagnostic tracing starting from clicking the Erase button (`MainWindow` -> `EraseDialog` -> `EraseEngine` -> `EraseSafety` -> `VolumeMapping`): logs build/environment details, full target snapshots, confirmation dialog selections/cancellations (omitting recovery passwords), preflight protected paths, step-by-step volume mapping/partition layout traces, volume lock/dismount Win32 codes, ATA taskfile registers and NVMe protocol command/completion status, polling transitions, and final verification, showing the log path in the result dialog.

Updated unsupported-disk handling so non-SATA/NVMe, HDD, USB, removable, RAID, and virtual physical disks with a valid storage descriptor and capacity open in read-only mode (`readable=true`, `supported=false`): metadata/SMART (where reported) and Disk Benchmark / Linear Read are enabled with descriptor/bus/removable/capacity identity rechecks and `IOCTL_DISK_GET_DRIVE_GEOMETRY` alignment fallback, while all hardware erase capabilities, UI triggers, dialogs, and backend gates remain strictly blocked.

## WinPE volume mapping fix · 0.3.1 — 2026-10-16

The user reported real-device read tests working and hardware erase blocked in WinPE on an HP EX900 containing Ubuntu/EFI. The screenshot shows ERROR_INVALID_FUNCTION during volume-to-disk mapping, before command dispatch; it does not identify which volume failed. Offline EFI is already allowed in WinPE and that policy is unchanged.

Added a read-only, fake-testable resolver: validated extents; positive WinPE RAM alias/mount-root and optical classification; and a strictly cross-checked basic-partition fallback for unsupported extents. Unknown/dynamic/spanned mappings remain blocked. Protected paths resolve mount roots before RAM exclusions; target locks remain mandatory and mapping is rechecked on locked handles. Preflight logs now identify the volume, method and numeric failure, and explicitly state that no erase was submitted. Command wire fields/submission are unchanged. Scope, API sources, tests and remaining real-WinPE validation are in `docs/WINPE_VOLUME_MAPPING.md`.

## Requested summary cards and portable working build — 2026-10-16

The user requested Host Writes, Power-on Days (hours / 24, one decimal), and controller-reported errors in the three cards following Health. Temperature/raw hours remain in the full report. The error card identifies its source: NVMe media/data-integrity errors or the existing ATA SMART 198 uncorrectable field; unavailable counters remain unknown and are never shown as zero. These are not advertised as write-only errors.

The user also explicitly requested working mode by default and a portable package. Fresh CMake configurations now default `SSDW_ENABLE_ERASE=ON`; Safe/Test is an explicit OFF build and its independent gate test remains. Existing caches preserve their value. Added a repeatable portable ZIP/SHA256 packaging script that requires an ON cache and a working-build marker in the EXE. All runtime erase protections remain unchanged. This request authorizes building/distributing the local artifact, not executing destructive commands on attached disks. See `docs/PORTABLE.md`.

## Visual refresh — 2026-10-16

Updated the native Win32 UI following the user's screenshots and requested disk-utility style: shared palette/fonts/DPI helpers, owner-drawn disk cards and action buttons, summary health/temperature/write/hour cards, a monospaced full report, modern Common Controls manifest and a resizable Linear Read window with metric cards/progress. Erase confirmation keeps its existing gates and Cancel default. No physical storage backend or statistics/cancellation algorithm was changed.

Added a separate `ssdw_ui_preview` executable with synthetic disks/read data and stub erase, without linking physical-device implementations. This allows visual QA without elevation or drive access. Automated Computer Use failed twice during environment setup, so interactive/UI/DPI validation remains pending. Scope, preview usage and manual cases: `docs/UI_REFRESH.md`.

## Project refactoring — 2026-10-15

Reviewed the application, storage backends, erase workflow, benchmark, database tools and build/test setup. The changes keep the existing UI behavior and hardware command sequences:

- Moved disk-details formatting into `src/app/DiskDetails.cpp`, leaving window/event/worker management in `MainWindow.cpp`. The rendering body was checked against its pre-refactoring source.
- Shared storage-descriptor decoding between synchronous diagnostics and overlapped Linear Read. The parser checks declared/returned lengths, offsets and string terminators, accepts unaligned buffers and publishes no partial identity on malformed data. UTF-8/ANSI decoding and trimming are preserved. Synchronous disk-length/device-number queries also reject truncated responses.
- Consolidated CMake target warnings, runtime linkage, database copying and test registration. Default erase remains OFF; enabled workflow tests still use fake devices, independently of the application's build mode.
- Database loading clears stale errors, rejects non-finite TBW and publishes records only after the whole file is read successfully. An empty database remains supported.
- Logger rejects repeated Open without replacing the active handle, reports startup write/flush failures and shares its health flag atomically with workers.

Regression coverage adds synthetic storage descriptors, malformed database/retry cases and repeated log opening. Hardware erase dispatch, read cancellation/draining and benchmark graph/statistics algorithms were not changed by this refactoring. Build/test results are recorded in `CHECKPOINT.md`; hardware/UI/MSVC validation remains a separate open step.

## Erase purpose clarified — 2026-10-15

The primary user scenario is complete hardware clearing for SSD reuse and possible performance recovery, following their practical use of Parted Magic. Default method selection now prefers Block Erase, then ATA enhanced/standard Security Erase or NVMe Format SES=1, then hardware sanitize overwrite if that is the remaining non-crypto option. Crypto sanitize is manual only. This does not guarantee a firmware/FTL reset, recovered speed or repaired wear. Existing explicit confirmation, capability/scope checks and no-automatic-fallback rules remain in force. Policy tests cover mixed/crypto-only capabilities and ordering; no hardware erase or benchmark is run to apply this clarification.

## Read benchmark — 2026-10-15

The user requested an AIDA64-style Disk Benchmark / Linear Read that works without assigned drive letters. Version 0.3.0 adds full sequential raw reads via a read-only `PhysicalDriveN` handle, with uncached/overlapped I/O, checked sector/DMA alignment, complete tail coverage, a speed graph/statistics, configurable block size and Stop. This explicitly authorizes transient user-sector reads for the benchmark; contents never enter logs/files and the buffer is wiped. It does not change erase verification. Tests use fake readers and a generated temporary file only; no real disk benchmark has been launched. See `docs/LINEAR_READ.md`.

## Hardware erase implementation — 2026-10-15

The user authorized implementing the next hardware erase milestone with Parted Magic Erase as the workflow reference. This authorizes source changes and offline testing, not execution against attached drives. Default builds remain Safe/Test; actual submission requires `SSDW_ENABLE_ERASE=ON`.

Implemented: ATA Sanitize block/crypto/overwrite, standard/enhanced Security Erase with an operator-saved recovery password, NVMe Sanitize block/crypto/overwrite, and WinPE Format (SES=1, preserved LBAF). A modal dialog requires explicit disk/method selection and literal `ERASE`. The worker reidentifies the retained disk handle before submission, protects Windows/boot/application/log volumes, holds volume locks, monitors real status, verifies completion and locks out further erase after an uncertain result.

Offline tests cover policy, command fields, fake-device success/refusal/timeout/identity changes, ATA-password cleanup and the disabled compile-time gate. The workflow test does not link physical device access. Hardware commands have not been executed. MSVC/SDK, GUI/VMware and disposable SATA/NVMe validation remain open release gates.

NVMe scope requires NN=1, CMIC=0 and a verified active NSID 1 with matching capacity. Format requires WinPE; Sanitize pass-through requires Windows 11 or WinPE. ATA destructive scope requires positive IDENTIFY SSD evidence. Existing passwords are not guessed/unlocked; no automatic unfreeze or method fallback is performed, and no user sectors are read for verification.

See `docs/HARDWARE_ERASE.md` for protocol references, platform limits, recovery and validation instructions.

## Historical milestone 1 safety contract (2026-10-03)

This repository starts in read-only mode. Until a later, explicitly reviewed milestone:

1. No ATA SANITIZE, ATA SECURITY ERASE, NVMe Sanitize, or NVMe Format command is submitted.
2. No software overwrite, TRIM fallback, filesystem format, or partition deletion exists.
3. Capability values come from device responses. Missing, malformed, or contradictory data becomes `Unknown` or `Unsupported`.
4. A SATA disk enters the supported scope only when both the SATA transport and solid-state nature are established without parsing its model name.
5. Rated TBW is shown only after a deterministic local-database match. Ambiguous matches return `Unknown`.

## Milestone 1 — read-only MVP

Planned deliverables:

- [x] Project skeleton and x64-only CMake configuration
- [x] Administrator manifest and Safe/Test compile definition
- [x] Physical-drive enumeration and strict scope classification (source complete)
- [x] ATA IDENTIFY and SMART read path (source complete)
- [x] NVMe Identify Controller/Namespace and Health Log read path (source complete)
- [x] Conservative capability parsing (source complete)
- [x] Compact Win32 GUI (source complete)
- [x] UTF-8 metadata-only logs (source complete)
- [x] Offline endurance database loader and matcher (source complete)
- [x] ATA Security-state and NVMe format/sanitize-status inspection (source complete)
- [x] Headless read-only controller probe (source complete)
- [x] Parser/matcher unit tests compiled and passed with MinGW-w64 x64
- [x] Successful WSL/MinGW-w64 x64 build and Windows-hosted test run
- [ ] Successful x64 build and test run on a machine with MSVC + Windows SDK
- [ ] Elevated read-only controller probe against real SATA/NVMe hardware
- [ ] VMware smoke test

## Environment note — 2026-10-03

WSL 2 with Ubuntu 26.04 is installed and now contains CMake, Ninja, and the MinGW-w64 x64 POSIX toolchain. A statically linked Windows x64 build completes successfully and `ssdw_tests.exe` passes when launched on the Windows host. MSVC/Windows SDK validation is still required for release confidence because MinGW header coverage and storage-driver behavior can differ.

The controller probe correctly rejects a non-elevated launch. An attempted UAC launch did not receive a confirmation on this host and was cancelled without opening a disk, so real-controller results are not yet claimed.

## Protocol references used for the read-only layer

The implementation is being constrained to public Microsoft interfaces:

- `IOCTL_STORAGE_QUERY_PROPERTY` for storage descriptors and NVMe protocol-specific Identify/Get Log Page requests.
- `IOCTL_ATA_PASS_THROUGH` for small synchronous ATA IDENTIFY and SMART reads.
- Windows storage descriptors for bus, removable-media, seek-penalty, and physical-size information.

The destructive stage is intentionally not started. It requires a separate review against the applicable ATA ACS and NVMe revisions plus the Microsoft StorNVMe command-support matrix, followed by dedicated disposable-hardware testing.

## Definition of the next safe checkpoint

Milestone 1 is safe to pause here: the sources compile, parser/matcher tests pass, the read-only probe enforces elevation, and all unverified work is clearly limited to MSVC/Windows SDK and elevated hardware/VM execution.
