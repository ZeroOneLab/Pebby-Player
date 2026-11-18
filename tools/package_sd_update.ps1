# Generate UPDATE.BIN = 16-byte header + input .bin
# Default input: App binary at the output path configured in Keil
# Default output: UPDATE.BIN in the directory containing this script
param(
    [string]$InputPath,
    [string]$OutputPath
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
while ($root) {
    $appConfig = Join-Path $root 'application\app_config.h'
    $projectPath = Join-Path $root 'board\MDK-ARM\Project.uvprojx'
    if ((Test-Path -LiteralPath $appConfig -PathType Leaf) -and
        (Test-Path -LiteralPath $projectPath -PathType Leaf)) { break }
    $root = Split-Path -Parent $root
}
if (-not $root) {
    throw "Pebby-Player project root not found above: $PSScriptRoot"
}

[xml]$project = Get-Content -LiteralPath $projectPath -Raw -Encoding UTF8
if (-not $InputPath) {
    $target = $project.SelectSingleNode('//TargetOption/TargetCommonOption')
    if (-not $target -or -not $target.OutputDirectory -or -not $target.OutputName) {
        throw 'App output directory or name not found in Project.uvprojx.'
    }
    $InputPath = [System.IO.Path]::GetFullPath([System.IO.Path]::Combine(
        (Split-Path -Parent $projectPath), [string]$target.OutputDirectory, "$($target.OutputName).bin"))
}
$InputPath = $InputPath.Trim().Trim('"') -replace '[\\/]+$', ''
if (-not $OutputPath) {
    $OutputPath = Join-Path $PSScriptRoot 'UPDATE.BIN'
}

$text = Get-Content -LiteralPath $appConfig -Raw -Encoding UTF8
$m = [regex]::Match($text, '#define\s+APP_FIRMWARE_VERSION\s+"(\d+)\.(\d+)\.(\d+)"')
if (-not $m.Success) { throw 'APP_FIRMWARE_VERSION not found in app_config.h' }

$major = [int]$m.Groups[1].Value
$minor = [int]$m.Groups[2].Value
$patch = [int]$m.Groups[3].Value
if ($major -gt 255 -or $minor -gt 255 -or $patch -gt 255) {
    throw 'version component must be 0..255'
}

if (-not (Test-Path -LiteralPath $InputPath -PathType Leaf)) {
    throw "App binary not found: $InputPath. Build the App in Keil or provide another App binary as InputPath."
}
$inputFull = (Resolve-Path -LiteralPath $InputPath).Path
$outputFull = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputPath)
if ($inputFull -eq $outputFull) {
    throw 'Input and output must be different files.'
}
$payload = [System.IO.File]::ReadAllBytes($inputFull)

# App 链接区域由 Keil 工程维护；分区变化时须同时更新独立 Boot 布局。
$region = $project.SelectSingleNode('//TargetArmAds/ArmAdsMisc/OnChipMemories/OCR_RVCT4')
$ram = $project.SelectSingleNode('//TargetArmAds/ArmAdsMisc/OnChipMemories/IRAM')
if (-not $region -or -not $ram) { throw 'App linker memory regions not found' }
$appStart = [Convert]::ToUInt32([string]$region.StartAddress, 16)
$maxSize = [Convert]::ToUInt32([string]$region.Size, 16)
$ramStart = [Convert]::ToUInt32([string]$ram.StartAddress, 16)
$ramSize = [Convert]::ToUInt32([string]$ram.Size, 16)
if ($payload.Length -lt 8 -or $payload.Length -gt $maxSize) {
    throw "invalid app size: $($payload.Length), allowed 8..$maxSize bytes"
}
$stack = [BitConverter]::ToUInt32($payload, 0)
$entry = [BitConverter]::ToUInt32($payload, 4)
if ($stack -lt $ramStart -or $stack -gt ($ramStart + $ramSize) -or ($stack -band 3) -ne 0 -or
    ($entry -band 1) -eq 0 -or $entry -lt $appStart -or $entry -ge ($appStart + $payload.Length)) {
    throw 'input vector table does not match the App linker region; do not package Boot or an image linked at another address'
}

# CRC32 (IEEE 802.3, same as zlib.crc32)
$table = New-Object 'uint32[]' 256
for ($i = 0; $i -lt 256; $i++) {
    [uint32]$c = $i
    for ($j = 0; $j -lt 8; $j++) {
        if ($c -band 1) { $c = [uint32](0xEDB88320 -bxor ($c -shr 1)) }
        else            { $c = [uint32]($c -shr 1) }
    }
    $table[$i] = $c
}
[uint32]$crc = [uint32]::MaxValue
foreach ($b in $payload) {
    $idx = [int](($crc -bxor $b) -band 0xFF)
    $crc = [uint32]($table[$idx] -bxor ($crc -shr 8))
}
$crc = [uint32]($crc -bxor [uint32]::MaxValue)

$version = [uint32](($major -shl 16) -bor ($minor -shl 8) -bor $patch)
$header = New-Object byte[] 16
[Array]::Copy([BitConverter]::GetBytes([uint32]0x57464250), 0, $header, 0, 4)
[Array]::Copy([BitConverter]::GetBytes($version),           0, $header, 4, 4)
[Array]::Copy([BitConverter]::GetBytes([uint32]$payload.Length), 0, $header, 8, 4)
[Array]::Copy([BitConverter]::GetBytes($crc),               0, $header, 12, 4)

$out = New-Object byte[] (16 + $payload.Length)
[Array]::Copy($header, 0, $out, 0, 16)
[Array]::Copy($payload, 0, $out, 16, $payload.Length)

$dir = Split-Path -Parent $outputFull
[System.IO.Directory]::CreateDirectory($dir) | Out-Null
$tempPath = Join-Path $dir ([System.IO.Path]::GetRandomFileName())
try {
    [System.IO.File]::WriteAllBytes($tempPath, $out)
    if ([System.IO.File]::Exists($outputFull)) {
        [System.IO.File]::Replace($tempPath, $outputFull, [NullString]::Value)
    } else {
        [System.IO.File]::Move($tempPath, $outputFull)
    }
} finally {
    [System.IO.File]::Delete($tempPath)
}

Write-Host ("input   : {0}" -f $inputFull)
Write-Host ("version : {0}.{1}.{2} (0x{3:X6})" -f $major, $minor, $patch, $version)
Write-Host ("app     : {0} bytes" -f $payload.Length)
Write-Host ("crc32   : 0x{0:X8}" -f $crc)
Write-Host ("output  : {0} ({1} bytes)" -f $outputFull, $out.Length)
