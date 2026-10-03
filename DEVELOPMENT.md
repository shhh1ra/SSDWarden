# Development log

## Safety contract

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
