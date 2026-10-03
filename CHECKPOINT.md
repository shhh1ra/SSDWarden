# Safe checkpoint — read-only MVP source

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
