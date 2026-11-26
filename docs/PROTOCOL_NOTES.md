# Read-only protocol notes

This file records the evidence boundary for the first SSDWarden milestone. It is not an authorization or implementation plan for destructive commands.

## Windows request paths

### Common inventory

`IOCTL_STORAGE_QUERY_PROPERTY` retrieves `STORAGE_DEVICE_DESCRIPTOR` and `DEVICE_SEEK_PENALTY_DESCRIPTOR`. `IOCTL_DISK_GET_LENGTH_INFO` supplies the physical disk length. The device number is checked with `IOCTL_STORAGE_GET_DEVICE_NUMBER` before the snapshot is accepted.

The transport filter is intentionally narrow:

| Windows bus type | Backend | Support decision |
|---|---|---|
| `BusTypeSata` | ATA | Requires a valid ATA IDENTIFY response and positive SSD evidence |
| `BusTypeNvme` | NVMe | Requires a valid NVMe Identify Controller response |
| Any other value | None | `Unsupported device` |

Removable media is rejected before support is granted. Model-name strings are never used to decide whether a disk is an SSD or supports erase.

### ATA reads

The ATA backend uses synchronous `IOCTL_ATA_PASS_THROUGH` requests for:

- IDENTIFY DEVICE (`0xEC`)
- SMART READ DATA (`SMART`, feature `0xD0`)
- SMART READ THRESHOLDS (`SMART`, feature `0xD1`)
- SMART RETURN STATUS (`SMART`, feature `0xDA`)

No SMART enable/disable command is issued. SMART attribute raw values remain visible because most attribute meanings and units are vendor-specific. A few common fields are exposed as conveniences, but unknown wear and host-write units are not inferred.

ATA capability parsing uses named fields in Microsoft's public `IDENTIFY_DEVICE_DATA` layout:

- word 59 sanitize and sanitize-method support bits;
- command-set support words for SMART and Security Feature Set;
- word 128 security/enhanced-security support;
- word 217 nominal media rotation rate (`1` for non-rotating media).

The same IDENTIFY response supplies ATA Security state from word 128: supported, enabled, locked, frozen, exhausted password attempts, enhanced erase and security level. Inventory reads do not change this state. The separately gated erase path uses these fields for preflight; see `HARDWARE_ERASE.md`.

Reference: [Microsoft `IDENTIFY_DEVICE_DATA`](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ata/ns-ata-_identify_device_data) and [`IOCTL_ATA_PASS_THROUGH`](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_ata_pass_through).

### NVMe reads

Identify and Get Log Page operations use `IOCTL_STORAGE_QUERY_PROPERTY` with `STORAGE_PROTOCOL_SPECIFIC_DATA`, as recommended by Microsoft for standard NVMe read operations. The implementation requests:

- Identify Controller (`CNS=1`, 4096 bytes);
- Identify Namespace (`CNS=0`, best-effort NSID 1, 4096 bytes);
- SMART / Health Information Log (log page `0x02`, 512 bytes).
- Sanitize Status Log (log page `0x81`, 512 bytes) when SANICAP advertises at least one sanitize method.

The namespace ID associated with an arbitrary `PhysicalDrive` is not exposed by the basic descriptor path used in this MVP. Therefore NSID 1 is only a best-effort supplement; `IOCTL_DISK_GET_LENGTH_INFO` remains the authoritative capacity source. Failure of this supplemental request is logged and does not manufacture namespace data.

Identify Controller parsing reads:

- Optional Admin Command Support (OACS) for Format NVM;
- Sanitize Capabilities (SANICAP) for crypto, block, and overwrite sanitize support;
- controller model, serial, firmware, and namespace count.
- Format NVM Attributes (FNA) for namespace scope, secure-erase scope, cryptographic-erase support, and all-namespaces identifier support.

Health counters are decoded as little-endian 128-bit values. Host writes use the NVMe-defined data-unit conversion of 1000 × 512 bytes per reported data unit.

Sanitize Status parsing records the reported state, global-data-erased bit, completed overwrite-pass count, original command dword 10, and controller estimates. Exact progress is shown only while SSTAT reports `In Progress`, using `SPROG / 65536 × 100`; it is never inferred from elapsed time. A controller value of `FFFFFFFFh` for an estimate is treated as not reported.

Reference: [Microsoft “Working with NVMe drives”](https://learn.microsoft.com/en-us/windows/win32/fileio/working-with-nvme-devices), [`NVME_IDENTIFY_CONTROLLER_DATA`](https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_identify_controller_data), [`NVME_HEALTH_INFO_LOG`](https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log), and the [NVM Express Base Specification](https://nvmexpress.org/specification/nvm-express-base-specification/).

## Endurance matching

Runtime data is loaded from `data/endurance.db`, which has no executable content and no network behavior. The source records live in `tools/endurance-db/sources/models.json` and require official-source provenance.

Current matching precedence:

1. exact SKU or exact IDENTIFY model plus capacity range;
2. curated alias plus vendor and capacity range;
3. otherwise `Not found`.

Family-substring matching is deliberately disabled in this milestone. It cannot be made reliably unambiguous without an explicit per-family discriminator, so returning `Unknown` is safer. Multiple records at the same best confidence return `Ambiguous`, and rated TBW is withheld.

## Destructive boundary

An explicit `SSDW_ENABLE_ERASE=OFF` Safe/Test build retains the plan-only action and cannot submit destructive commands. By user request on 2026-10-16, fresh configurations and the portable package default to `SSDW_ENABLE_ERASE=ON`. This working build has a separately confirmed hardware erase path, documented in `HARDWARE_ERASE.md` with protocol fields, Windows/WinPE limits, system protection and ATA-password recovery.

The hardware erase source has policy and fake-device workflow coverage, but real hardware validation is still required for:

- exact ATA ACS/NVMe revision and command fields;
- Windows/WinPE command support and controller pass-through behavior;
- freeze/lock state, namespace scope, and system-disk protection;
- actual progress/status log pages and completion rules;
- identity revalidation immediately before submission;
- dedicated disposable SATA and NVMe hardware tests.
