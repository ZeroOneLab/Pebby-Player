# DEPRECATED: F103-era script. Current target is STM32F401RE + HAL; use Keil MDK.
# Kept only as a historical reference; do not use its F103 startup/include assumptions.
# Full build + link check using ARM GCC when Keil MDK is unavailable.
# Compile units are taken from Project.uvprojx so the evidence is same-source as the Keil build.
# Usage:  powershell -ExecutionPolicy Bypass -File tools\gcc_full_build_check.ps1
$ErrorActionPreference = 'Continue'
Set-Location (Join-Path $PSScriptRoot '..')

$raw  = Get-Content 'board\MDK-ARM\Project.uvprojx' -Raw
$incs = [regex]::Matches($raw, '<IncludePath>([\s\S]*?)</IncludePath>') |
        Sort-Object { $_.Groups[1].Value.Length } -Descending |
        Select-Object -First 1
$incList = ($incs.Groups[1].Value -split ';') |
           Where-Object { $_ -match '\S' } |
           ForEach-Object { $_.Trim() -replace '\\','/' -replace '^\.\./\.\./','' }
$extraInc = @(
    'board/stm32f10x/STM32F10x_StdPeriph_Driver/inc',
    'board/stm32f10x/CMSIS/CM3/CoreSupport',
    'board/stm32f10x/CMSIS/CM3/DeviceSupport/ST/STM32F10x',
    'framework/middleware/FreeRTOS/portable/GCC/ARM_CM3'
)
$incArgs = ($incList + $extraInc) | Sort-Object -Unique | ForEach-Object { "-I$_" }
$defArgs = @('-DUSE_STDPERIPH_DRIVER', '-DSTM32F10X_HD', '-DHSE_VALUE=8000000')

$units = [regex]::Matches($raw, '<FilePath>([^<]+\.(?:c|s|S))</FilePath>') |
         ForEach-Object { $_.Groups[1].Value -replace '\\','/' -replace '^\.\./\.\./','' }

$objDir = Join-Path $env:TEMP 'zo_gcc_build'
if (Test-Path $objDir) { Remove-Item -Recurse -Force $objDir }
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

$cfiles = @($units | Where-Object { $_ -match '\.c$' })
# 工程 uvprojx 里挂的是 startup_stm32f10x_md.s，但目标器件 STM32F103RC 属高密度
# （代码用到 TIM5 / UART4 / UART5），故 GCC 验证统一使用高密度启动文件
$sfile  = @('board/stm32f10x/CMSIS/CM3/DeviceSupport/ST/STM32F10x/startup/gcc_ride7/startup_stm32f10x_hd.s')

Write-Output "include dirs : $($incArgs.Count)"
Write-Output "c files      : $($cfiles.Count)"
Write-Output "asm files    : $($sfile.Count)"
Write-Output ''

$objs   = @()
$failed = @()
$warned = @()
$n = 0

foreach ($f in $cfiles) {
    $n++
    $obj = Join-Path $objDir (('{0:d3}_' -f $n) + ($f -replace '[\\/]','_') + '.o')
    $out = & arm-none-eabi-gcc -c -mcpu=cortex-m3 -mthumb -std=c99 -Wall -Wextra -Wno-unused-parameter -O1 @defArgs @incArgs -o $obj $f 2>&1 | Out-String
    $msgs  = @($out -split "`n" | Where-Object { $_ -match ':\d+:\d+: (error|warning)' })
    $errs  = @($msgs | Where-Object { $_ -match ': error' })
    $warns = @($msgs | Where-Object { $_ -match ': warning' })

    if ($LASTEXITCODE -ne 0 -or $errs.Count -gt 0) {
        $failed += $f
        Write-Output "ERROR  $f"
        $errs | Select-Object -First 5 | ForEach-Object { Write-Output "       $_" }
    } elseif ($warns.Count -gt 0) {
        $warned += $f
        Write-Output "WARN   $f ($($warns.Count))"
        $warns | Select-Object -First 3 | ForEach-Object { Write-Output "       $_" }
    }
    if (Test-Path $obj) { $objs += $obj }
}

if ($sfile.Count -gt 0) {
    $sObj = Join-Path $objDir 'startup.o'
    & arm-none-eabi-gcc -c -mcpu=cortex-m3 -mthumb -x assembler-with-cpp @defArgs @incArgs -o $sObj $sfile[0] 2>&1 | Out-Null
    if ($LASTEXITCODE -eq 0) { $objs += $sObj } else { Write-Output "ERROR  $($sfile[0])" }
}

Write-Output ''
Write-Output "compiled objects : $($objs.Count)"
Write-Output "failed files     : $($failed.Count)"
Write-Output "warned files     : $($warned.Count)"

if ($failed.Count -eq 0) {
    $mapFile = Join-Path $objDir 'Project.map'
    $elf     = Join-Path $objDir 'Project.elf'
    $ldFlag  = @('-Wl,--gc-sections', "-Wl,-Map=$mapFile")
    $ldPath  = 'board/stm32f10x/CMSIS/CM3/DeviceSupport/ST/STM32F10x/startup/gcc_ride7/stm32f10x_flash.ld'
    if (Test-Path $ldPath) { $ldFlag += @('-T', $ldPath) } else { $ldFlag += @('-nostartfiles', '-Wl,-e,Reset_Handler') }
    $linkOut = & arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb @ldFlag -o $elf @objs -lm 2>&1 | Out-String
    if ($LASTEXITCODE -eq 0) {
        Write-Output ''
        Write-Output '========== LINK OK =========='
    } else {
        Write-Output ''
        Write-Output "========== LINK FAILED (exit $LASTEXITCODE) =========="
        @($linkOut -split "`n" | Where-Object { $_ -match 'undefined reference|multiple definition|error' }) |
            Select-Object -First 30 | ForEach-Object { Write-Output $_ }
    }
} else {
    Write-Output ''
    Write-Output 'link skipped: compile failures present'
}
