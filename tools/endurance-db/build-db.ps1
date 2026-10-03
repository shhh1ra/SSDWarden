[CmdletBinding()]
param(
    [string]$SourcePath = (Join-Path $PSScriptRoot 'sources\models.json'),
    [string]$OutputPath = (Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'data\endurance.db')
)

$ErrorActionPreference = 'Stop'

& (Join-Path $PSScriptRoot 'validate-db.ps1') -SourcePath $SourcePath

function Encode-Field {
    param([AllowNull()][object]$Value)
    if ($null -eq $Value) { return '' }
    $bytes = [Text.Encoding]::UTF8.GetBytes([string]$Value)
    $builder = New-Object Text.StringBuilder
    foreach ($byte in $bytes) {
        $isSafe = ($byte -ge 0x30 -and $byte -le 0x39) -or
                  ($byte -ge 0x41 -and $byte -le 0x5A) -or
                  ($byte -ge 0x61 -and $byte -le 0x7A) -or
                  $byte -in @(0x2D, 0x2E, 0x5F, 0x7E)
        if ($isSafe) {
            [void]$builder.Append([char]$byte)
        } else {
            [void]$builder.Append('%')
            [void]$builder.Append($byte.ToString('X2'))
        }
    }
    return $builder.ToString()
}

function Join-IdentifierList {
    param($Values)
    $items = @($Values | Where-Object { -not [string]::IsNullOrWhiteSpace([string]$_) })
    return ($items -join [char]0x1F)
}

$json = Get-Content -LiteralPath $SourcePath -Raw -Encoding UTF8
$records = @($json | ConvertFrom-Json)
if ($json.Trim() -eq '[]') { $records = @() }

$lines = New-Object 'System.Collections.Generic.List[string]'
$lines.Add('SSDWDB1')
foreach ($record in $records) {
    $fields = @(
        $record.vendor,
        $record.family,
        $record.interface,
        (Join-IdentifierList $record.exact_models),
        (Join-IdentifierList $record.skus),
        (Join-IdentifierList $record.aliases),
        $record.nominal_capacity_gb,
        $record.capacity_min_bytes,
        $record.capacity_max_bytes,
        $record.rated_tbw,
        $record.warranty_years,
        $record.source.type,
        $record.source.title,
        $record.source.url,
        $record.source.checked,
        $record.notes
    )
    $encoded = @($fields | ForEach-Object { Encode-Field $_ })
    $lines.Add($encoded -join "`t")
}

$outputDirectory = Split-Path -Parent $OutputPath
if (-not (Test-Path -LiteralPath $outputDirectory)) {
    [void](New-Item -ItemType Directory -Path $outputDirectory -Force)
}
$utf8NoBom = New-Object Text.UTF8Encoding($false)
[IO.File]::WriteAllLines($OutputPath, $lines, $utf8NoBom)
Write-Host "Built $OutputPath with $($records.Count) record(s)."

