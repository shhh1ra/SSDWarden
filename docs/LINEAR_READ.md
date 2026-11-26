# Disk Benchmark — Linear Read

The user requested this feature on 2026-10-15, using [AIDA64 Disk Benchmark](https://www.aida64.com/user-manual/benchmarks/disk-benchmark) as the workflow reference. It is a full sequential read test of a physical SATA/NVMe SSD, available in both Safe/Test and erase-enabled builds.

## Using the test

1. Refresh and select a physical SSD in the main window.
2. Open **DISK TEST / LINEAR READ**.
3. Select the block size (64 KiB–16 MiB; default 8 MiB) and press **Start**.
4. Watch the speed graph over disk position, Current/Minimum/Maximum/Average MB/s, elapsed time and progress. **Stop** cancels the test; **Clear** resets the chart after it stops. Closing an active test requests cancellation and waits for pending I/O to finish.

The path is `\\.\PhysicalDriveN`, opened with `GENERIC_READ`, `OPEN_EXISTING`, `FILE_FLAG_NO_BUFFERING` and `FILE_FLAG_OVERLAPPED`. No drive letter, partition, mounted filesystem or temporary file on the tested disk is needed. Unpartitioned disks and disks without assigned letters use exactly the same path. Starting in version 0.3.2, physical disks outside the hardware-erase scope (such as USB drives, SATA HDDs, removable media, RAID, and virtual disks) can also run Linear Read in read-only mode as long as Windows reports a valid storage descriptor and positive byte length; hardware erase remains strictly disabled for them.

The module uses read-only storage queries and `ReadFile`; it contains no write, erase, partition, volume-lock/dismount or format operation. It can read a system SSD, although system/background activity influences its measured speed. The benchmark window excludes erase and refresh operations in this application. An uncertain erase result also blocks starting the benchmark.

## What is measured

The test reads every logical sector in increasing order, once, from byte zero to the disk's reported length. The last request may be smaller than the selected block but remains logical-sector aligned. Disk number, length, Windows descriptor identity and transport are rechecked on the retained handle before reading and after a completed pass. A changed/incomplete identity or unavailable/invalid alignment prevents a successful result.

Buffer alignment follows the physical sector size and storage-adapter alignment mask; offsets/lengths follow logical sectors. This follows Microsoft's [uncached I/O requirements](https://learn.microsoft.com/en-us/windows/win32/fileio/file-buffering).

This is a single outstanding request (QD1) test. The OS file cache is bypassed; controller caches and background I/O still affect results. MB/s means 1,000,000 bytes/second. Graph samples aggregate measured reads over approximately 250 ms; the last interval may be shorter. Min/max cover these measured intervals. Average is total fully completed bytes divided by elapsed scan time, rather than an average of displayed rates. Old chart points are downsampled when necessary to bound memory; summary statistics retain all intervals.

Read errors, short reads, device removal and timeouts stop the scan at the failing byte/LBA. No region is silently skipped and the app does not retry or mark a partial scan completed. A completed pass means the OS/driver returned all requested logical blocks without a read error; it does not prove the health of every physical NAND cell or compare data to a known original.

## Cancellation and data handling

The GUI stays responsive while a worker handles I/O. Stop requests cancellation of the current overlapped operation. A request exceeding 30 seconds is also cancelled. As [Microsoft documents](https://learn.microsoft.com/en-us/windows/win32/fileio/canceling-pending-i-o-operations), cancellation depends on the driver: the worker retains the handle, buffer, event and OVERLAPPED until terminal completion. A defective driver can delay stopping beyond the timeout; the UI keeps waiting rather than freeing an in-use buffer.

The feature explicitly extends the original metadata-only read scope: it reads user-addressable sectors into a transient aligned buffer to measure throughput. It never displays, saves or logs sector contents. The buffer is wiped before release. Logs contain only target metadata, options, byte counts, speeds, status and errors. The hardware-erase verification path remains metadata/status-only.

## Validation

`ssdw_linear_read_tests.exe` uses a fake reader/clock to check exact sequential coverage, final-sector handling, offsets above 4 GiB, geometry, statistics, bounded graph memory, Stop and failures. `ssdw_read_io_tests.exe` exercises the actual uncached overlapped reader on a generated temporary fixture file, verifies offsets/EOF/cancellation/errors and confirms its contents are unchanged. These tests do not read a physical SSD or existing user files.

Still required: interactive GUI/high-DPI tests, MSVC/Windows SDK build, and actual Windows/WinPE testing of unpartitioned SATA/NVMe SSDs, 512e/4Kn alignment, missing drive letters, Stop, controller errors and device disappearance. Physical-disk throughput was not measured during development.
