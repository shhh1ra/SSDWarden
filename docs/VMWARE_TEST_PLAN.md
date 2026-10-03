# VMware read-only MVP test plan

VMware testing validates application behavior and error handling only. It is not evidence that physical SSD sanitize/erase is correct or even available.

## Setup

1. Build `Release|x64` with MSVC and the current Windows SDK.
2. Copy `SSDWarden.exe` and the adjacent `data` directory into a Windows 10/11 x64 VM and a WinPE x64 image.
3. Start the application elevated.
4. Preserve the generated metadata-only log after each case.

## Cases

| Case | Expected result |
|---|---|
| No accessible physical disk | Window remains responsive; explanatory empty state and log entry |
| Virtual SCSI disk | Listed as `Unsupported device`; test-plan button disabled |
| Access denied | No crash; clear diagnostic and no protocol request claimed successful |
| Malformed/truncated protocol response | Rejected as invalid; health/capabilities remain unknown |
| Missing endurance database | App starts; rated TBW is `Unknown`; error is logged |
| Empty endurance database | App starts; database match is `Not found` |
| Exact fixture model/capacity | Exact-model confidence and recorded TBW returned |
| Unknown fixture model | `Not found`; no vendor/capacity guess |
| Ambiguous fixture records | `Ambiguous`; rated TBW withheld |
| Test-mode plan button | Log contains `Would execute`; disk contents are unchanged |
| Device disappears during refresh | No crash; understandable Device not found/disappeared diagnostic |

## Physical-device follow-up

Read-only validation on real SATA and NVMe SSDs is still required for controller compatibility, IDENTIFY/health layouts, model strings, and capability reporting. Destructive testing is a separate future stage and must use disposable non-system SSDs only.

