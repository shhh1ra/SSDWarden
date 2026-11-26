# Hardware erase: implementation and validation boundary

## Primary service scenario

The user clarified that erase is primarily used to clear the whole SSD before reuse and, where the firmware allows it, recover performance degraded by its previous data/flash-management state. This is the same practical use case they have for Parted Magic Erase. Performance recovery is possible, not a guaranteed outcome of command completion. [Samsung describes Secure Erase as a reset option for performance/operation issues](https://semiconductor.samsung.com/consumer-storage/support/faqs/internalssd-product-information/); [Kingston describes its firmware-managed clearing of user data and flash-management state](https://www.kingston.com/unitedkingdom/en/blog/personal-storage/how-to-securely-erase-ssd).

Default recommendations now prefer ATA Sanitize Block Erase → Enhanced Security Erase → Security Erase → supported hardware Sanitize Overwrite; for NVMe, Sanitize Block Erase → Format User Data Erase (SES=1; WinPE) → supported hardware Sanitize Overwrite. These are preflight recommendations, never automatic fallback after a failed command. The internal erase algorithm, including that of ATA Enhanced Security Erase, depends on firmware; a protocol name is not proof that physical NAND/FTL state was reset in a particular way.

Crypto-only sanitize remains selectable manually, but is never the default performance-use-case recommendation: making data inaccessible by changing keys alone does not establish that free-block/FTL state has been refreshed. The UI distinguishes a manual crypto option from having no supported methods.

The app does not issue undocumented controller/FTL resets, clear SMART/TBW/wear counters, repair worn NAND or report that speed improved solely because erase completed. Linear Read is a separate read-throughput/error test; it cannot establish recovery of write performance. No benchmark or second erase is started automatically.

## Reference and scope

The workflow reference is [Parted Magic Secure Erase](https://partedmagic.com/secure-erase/). Its documented Linux approach uses `hdparm` for ATA and `nvme-cli` for NVMe. SSDWarden follows device-driven method selection and the distinction between sanitize and password-based Security Erase, adapted to Windows APIs. It does not claim to port Parted Magic's source. Crypto methods require an explicit choice; no physical disk is selected on launch/refresh.

SSDWarden keeps its original SATA SSD/NVMe SSD scope. No software-wipe fallback, filesystem formatting, TRIM, partition deletion, automatic method switching, retry, suspend/unfreeze or network access was added. The specification prohibits reading user sectors: completion is verified from protocol status and metadata, not sector sampling. This implementation makes no sanitization certificate or compliance claim.

## Build and platform

As requested by the user on 2026-10-16, `SSDW_ENABLE_ERASE=ON` is now the default for a fresh configuration and the portable package. Runtime target/method confirmation and all safety checks still apply. Use `SSDW_ENABLE_ERASE=OFF` explicitly for a Safe/Test binary that cannot submit hardware erase commands. Existing CMake caches retain their configured value until explicitly changed. Compilation/offline tests do not establish correctness on real hardware.

| Reference Linux path | Windows implementation |
|---|---|
| ATA sanitize block/crypto/overwrite | 48-bit `IOCTL_ATA_PASS_THROUGH`, B4h |
| ATA standard/enhanced Security Erase | User/high temporary password; F1h → F3h → F4h, 512-byte PIO payload |
| NVMe sanitize block/crypto/overwrite | `IOCTL_STORAGE_PROTOCOL_COMMAND`, 84h; Sanitize Status log 81h |
| NVMe Format User Data Erase | WinPE only; 80h, NSID 1, SES=1, original LBAF |

Microsoft's [StorNVMe support matrix](https://learn.microsoft.com/en-us/windows-hardware/drivers/storage/stornvme-command-set-support) distinguishes Windows/WinPE command paths. SSDWarden permits Sanitize pass-through on Windows 11 or WinPE, and Format only in WinPE. It does not substitute crypto-specific `IOCTL_STORAGE_REINITIALIZE_MEDIA` behavior for a selected user-data erase. Driver/controller refusal is always an error, even when Identify advertises the method.

## Protocol review

References: [T13 ACS-4 draft index](https://www.t13.org/docsearch?title=ATA%2FATAPI%20Command%20Set%20-%204), [hdparm definitions](https://github.com/kangtastic/hdparm/blob/master/hdparm.h), [hdparm command implementation](https://github.com/kangtastic/hdparm/blob/master/hdparm.c), [Microsoft ATA pass-through](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_ata_pass_through), the Windows SDK `nvme.h`, and [Microsoft NVMe API guidance](https://learn.microsoft.com/en-us/windows/win32/fileio/working-with-nvme-devices). The T13 PDF endpoint was unavailable during this review; ATA field encodings were cross-checked with the published hdparm implementation used by the reference workflow. Direct normative ACS review remains a release prerequisite.

ATA B4h uses these 48-bit fields:

| Operation | Feature | LBA | Count |
|---|---|---|---|
| Status | 0000h | 0 | 0; never clear failure |
| Block erase | 0012h | 0000_426B_4572h | 0 |
| Crypto scramble | 0011h | 0000_4372_7970h | 0 |
| Hardware overwrite | 0014h | 4F57_0000_0000h | 1, zero pattern |

Returned ATA status must be nonzero, not FFh, with BSY/DRQ/DF/ERR clear. Sanitize COUNT bits 15/14/13 encode success/in-progress/frozen; LBA[15:0] supplies real progress. Status queries do not clear failures or unfreeze the controller. Security Frozen and Sanitize Frozen are distinct checks.

ATA Security word 0 selects the user password and high security. ERASE UNIT alone sets the enhanced bit when selected. Existing enabled/locked passwords, unknown security state and exhausted attempts are blocked. Security Erase also rejects Security Frozen. A successful UNIT is followed by verification that Security is disabled/unlocked.

NVMe SANACT=2/3/4 selects block/overwrite/crypto. Overwrite sets OWPASS=1 with a zero hardware pattern; AUSE/NDAS/reserved bits remain zero. Driver protocol status, error code and any returned NVMe error status are checked.

Sanitize may affect the NVM subsystem. Until complete topology discovery is implemented, erase requires NN=1, CMIC=0, an active namespace list containing only NSID 1, and matching namespace/physical-disk capacity. Unknown/shared/multi-namespace configurations are blocked. Format preserves LBAF and rejects metadata, protection information or extended formatting it cannot preserve safely.

## Runtime protection

1. Display physical disk number, model, serial, exact capacity and selected method.
2. Require literal `ERASE`; changing the method clears confirmation. Cancel is the default action.
3. Security Erase requires an operator-saved recovery password: 1–32 printable ASCII characters without spaces. The visible default is `ssdw-erase`, and it can be changed. The operator acknowledges saving it outside the target; passwords never enter the log.
4. Reopen and reidentify the disk. Compare number, model, serial, capacity, protocol and firmware against the immutable confirmation. Destructive SATA scope requires positive IDENTIFY SSD evidence; seek-penalty inference alone is insufficient.
5. Protect running Windows, application and log volumes. Outside WinPE, conservatively block EFI/active MBR boot partitions. Physical media holding a WinPE executable/log remains protected; an actual PE RAM disk is excluded from physical mapping.
6. Enumerate volume extents. Version 0.3.1 additionally recognizes proven WinPE RAM/optical auxiliary volumes and cross-checks ordinary basic-partition mapping against the physical layout when the extents query is unsupported. Unresolved mappings and multi-disk target volumes still block erasure. Lock/dismount all target volumes, recheck mapping on locked handles and retain them. Pagefile/system/in-use or unlockable volumes cannot pass. See `WINPE_VOLUME_MAPPING.md` for proof requirements and diagnostics.
7. Recheck identity/capabilities on the same physical handle after locking, perform method-specific preflight and submit exactly one chosen operation.

The GUI uses a worker thread and prevents normal window close/shutdown during an operation. Idle sleep is inhibited. Forced termination, explicit system power actions or power loss cannot be prevented.

## Completion and recovery

Sanitize is asynchronous. ATA completion requires the device success bit; NVMe requires a successful state, the matching sanitize command dword 10 and Global Data Erased. Acceptance alone is not success. Security Erase and Format use synchronous command completion plus fresh security/namespace validation. Every successful path rechecks identity/state again. Percentages come only from device status.

Timeout, disappearance, malformed/unrecognized status or interrupted monitoring yields UNKNOWN and blocks further erase operations in that application session. The disk may still be erasing after a timeout/process exit. Keep power connected and inspect status before any retry. The 24-hour command/monitor bound is not an estimated duration or fake progress.

Security Erase temporarily enables ATA Security. If setup/PREPARE fails before UNIT is attempted, the app tries to remove only its newly installed password on the verified unlocked disk and confirms Security is disabled. Once UNIT has been attempted, uncertain completion never triggers cleanup into a potentially active erase.

A crash, power loss or UNIT timeout can leave the drive password-enabled/locked. Keep the saved password. Recovery can require a Linux live environment and a trusted ATA utility, using that exact user password to unlock and disable Security after verifying model/serial and erase status. SSDWarden does not guess or recover arbitrary existing passwords. Parted Magic documents the [same temporary-password recovery concern](https://partedmagic.com/secure-erase/).

## Validation before release

Tests cover core parsers, target policy, protocol vectors, fake-device success/refusal/timeouts, identity changes, password rollback, and an independent disabled compile-time gate. The workflow test replaces every physical-device entry point and never links the real storage backend.

Still required: MSVC/SDK build, direct normative ACS/NVMe review, GUI/high-DPI smoke tests, real read-only probe, and dedicated disposable SATA/NVMe tests in Windows/WinPE. Exercise controller refusal, frozen/security states, unplug/timeouts, returned 48-bit registers, namespace queries and interrupted-password recovery. VMware can validate UI/refusal behavior but cannot establish real controller correctness.
