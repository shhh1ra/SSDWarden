[CmdletBinding()]
param(
    [string]$BuildDirectory = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build-portable'),
    [string]$OutputDirectory = (Join-Path (Split-Path -Parent $PSScriptRoot) 'dist')
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$BuildDirectory = (Resolve-Path -LiteralPath $BuildDirectory).Path
$cache = Get-Content -LiteralPath (Join-Path $BuildDirectory 'CMakeCache.txt') -Raw
if ($cache -notmatch '(?m)^SSDW_ENABLE_ERASE:BOOL=ON\r?$') {
    throw 'The requested working-mode portable package requires SSDW_ENABLE_ERASE=ON.'
}
$executable = Join-Path $BuildDirectory 'SSDWarden.exe'
if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
    $executable = Join-Path $BuildDirectory 'Release\SSDWarden.exe'
}
if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) { throw 'Build SSDWarden before packaging.' }
$binaryText = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes($executable))
if (-not $binaryText.Contains('Hardware erase build; explicit target confirmation required.')) {
    throw 'The executable does not contain the working-mode startup marker. Rebuild it first.'
}
$projectFile = Get-Content -LiteralPath (Join-Path $projectRoot 'CMakeLists.txt') -Raw
if ($projectFile -notmatch 'project\(SSDWarden VERSION ([0-9.]+)') { throw 'Cannot determine package version.' }
$bundleName = "SSDWarden-$($Matches[1])-win64"
$outputFull = if ([IO.Path]::IsPathRooted($OutputDirectory)) { [IO.Path]::GetFullPath($OutputDirectory) }
    else { [IO.Path]::GetFullPath((Join-Path $PWD $OutputDirectory)) }
New-Item -ItemType Directory -Path $outputFull -Force | Out-Null
$staging = Join-Path $outputFull ('.package-' + [Guid]::NewGuid().ToString('N'))
$bundle = Join-Path $staging $bundleName
try {
    New-Item -ItemType Directory -Path (Join-Path $bundle 'data'), (Join-Path $bundle 'docs') -Force | Out-Null
    Copy-Item -LiteralPath $executable -Destination (Join-Path $bundle 'SSDWarden.exe')
    Copy-Item -LiteralPath (Join-Path $projectRoot 'data\endurance.db') -Destination (Join-Path $bundle 'data\endurance.db')
    Copy-Item -LiteralPath (Join-Path $projectRoot 'docs\PORTABLE.md') -Destination (Join-Path $bundle 'README.md')
    foreach ($document in @('HARDWARE_ERASE.md', 'LINEAR_READ.md', 'UI_REFRESH.md', 'WINPE_VOLUME_MAPPING.md')) {
        Copy-Item -LiteralPath (Join-Path $projectRoot "docs\$document") -Destination (Join-Path $bundle "docs\$document")
    }
    $archive = Join-Path $outputFull "$bundleName.zip"
    Compress-Archive -LiteralPath $bundle -DestinationPath $archive -CompressionLevel Optimal -Force
    $hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    Set-Content -LiteralPath "$archive.sha256" -Value "$hash  $bundleName.zip" -Encoding ASCII
    Get-Item -LiteralPath $archive | Select-Object FullName, Length
    Write-Output "SHA256: $hash"
} finally {
    # Cleanup is limited to this invocation's generated staging directory.
    $stagingFull = [IO.Path]::GetFullPath($staging)
    $expectedPrefix = $outputFull.TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    if (-not $stagingFull.StartsWith($expectedPrefix, [StringComparison]::OrdinalIgnoreCase) -or
        [IO.Path]::GetFileName($stagingFull) -notmatch '^\.package-[0-9a-f]{32}$') {
        throw "Refusing staging cleanup outside the output directory: $stagingFull"
    }
    if (Test-Path -LiteralPath $stagingFull) { Remove-Item -LiteralPath $stagingFull -Recurse -Force }
}
