[CmdletBinding()]
param(
    [string]$SourcePath = (Join-Path $PSScriptRoot 'sources\models.json')
)

$ErrorActionPreference = 'Stop'

function Require-Text {
    param($Value, [string]$Field, [int]$Index)
    if ($null -eq $Value -or [string]::IsNullOrWhiteSpace([string]$Value)) {
        throw "Record $Index has an empty '$Field'."
    }
}

if (-not (Test-Path -LiteralPath $SourcePath -PathType Leaf)) {
    throw "Source database not found: $SourcePath"
}

$json = Get-Content -LiteralPath $SourcePath -Raw -Encoding UTF8
$records = @($json | ConvertFrom-Json)
if ($json.Trim() -eq '[]') { $records = @() }

$seenKeys = @{}
for ($index = 0; $index -lt $records.Count; $index++) {
    $record = $records[$index]
    Require-Text $record.vendor 'vendor' $index
    Require-Text $record.family 'family' $index
    Require-Text $record.interface 'interface' $index
    if ($record.interface -notin @('ata', 'nvme')) {
        throw "Record $index has unsupported interface '$($record.interface)'."
    }

    $identifiers = @($record.exact_models) + @($record.skus) + @($record.aliases)
    $identifiers = @($identifiers | Where-Object { -not [string]::IsNullOrWhiteSpace([string]$_) })
    if ($identifiers.Count -eq 0) {
        throw "Record $index must have at least one exact model, SKU, or alias."
    }
    if ([uint64]$record.capacity_min_bytes -eq 0 -or
        [uint64]$record.capacity_min_bytes -gt [uint64]$record.capacity_max_bytes) {
        throw "Record $index has an invalid capacity range."
    }
    if ([decimal]$record.rated_tbw -le 0) {
        throw "Record $index has an invalid rated_tbw."
    }

    Require-Text $record.source.type 'source.type' $index
    Require-Text $record.source.title 'source.title' $index
    Require-Text $record.source.url 'source.url' $index
    Require-Text $record.source.checked 'source.checked' $index
    if ($record.source.type -notmatch '^manufacturer_') {
        throw "Record $index source.type must identify an official manufacturer source."
    }
    $checkedDate = [datetime]::MinValue
    if (-not [datetime]::TryParseExact([string]$record.source.checked, 'yyyy-MM-dd',
            [Globalization.CultureInfo]::InvariantCulture,
            [Globalization.DateTimeStyles]::None, [ref]$checkedDate)) {
        throw "Record $index source.checked must use yyyy-MM-dd."
    }

    foreach ($identifier in $identifiers) {
        $normalized = ([string]$identifier).Trim().ToUpperInvariant()
        $key = "$($record.interface)|$normalized|$($record.capacity_min_bytes)|$($record.capacity_max_bytes)"
        if ($seenKeys.ContainsKey($key)) {
            throw "Record $index duplicates identifier/capacity key from record $($seenKeys[$key]): $identifier"
        }
        $seenKeys[$key] = $index
    }
}

Write-Host "Validated $($records.Count) endurance record(s)."

