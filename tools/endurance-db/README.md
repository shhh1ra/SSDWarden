# Endurance database tooling

`sources/models.json` is the human-readable source of truth. `build-db.ps1` converts validated records into the compact, dependency-free `data/endurance.db` file consumed by SSDWarden.

The runtime application never performs a network request. Research is a separate manual developer activity, and every record must preserve an official manufacturer source.

## Source record shape

```json
{
  "vendor": "Example Vendor",
  "family": "Example Family",
  "interface": "nvme",
  "exact_models": ["Exact IDENTIFY model"],
  "skus": ["EXACT-SKU"],
  "aliases": [],
  "nominal_capacity_gb": 1000,
  "capacity_min_bytes": 999000000000,
  "capacity_max_bytes": 1001000000000,
  "rated_tbw": 600,
  "warranty_years": 5,
  "source": {
    "type": "manufacturer_datasheet",
    "title": "Official product data sheet",
    "url": "https://manufacturer.example/document",
    "checked": "2026-10-02"
  },
  "notes": "Optional provenance notes"
}
```

The example is a schema illustration, not a real product claim, and is intentionally not present in the database. Do not add a value until its official source has been checked.

`test-fixtures/models.valid.json` is likewise synthetic and exists only to exercise the validator/builder. Its `.invalid` URL and fixture names must never be copied into the shipped runtime database.

## Commands

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\endurance-db\validate-db.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\endurance-db\build-db.ps1
```

The builder invokes validation first. An empty source array is valid and produces a database that safely returns `Not found` for every disk.
