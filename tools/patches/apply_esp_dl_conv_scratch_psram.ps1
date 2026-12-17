<#
.SYNOPSIS
    Makes esp-dl's C-kernel conv scratch buffer prefer PSRAM over internal RAM.

.DESCRIPTION
    dl_conv_loop_common.hpp conv_c_scratch_alloc() tried internal RAM first. On the
    Tab5 internal RAM is at 10-19 KB free (bench1, 2026-12-17, heapwatch), so each
    conv scratch of a few KB can starve other tasks ("ALLOC FAILED ... internal
    free now 1783 B"). The scratch is per tile and short-lived, so PSRAM is fast
    enough. Internal RAM stays as the fallback.

    Idempotent. Marker: QMX_ESPDL_SCRATCH_PSRAM.

.HOW TO USE
    powershell -ExecutionPolicy Bypass -File tools/patches/apply_esp_dl_conv_scratch_psram.ps1
#>
$ErrorActionPreference = "Stop"
$repo   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$target = Join-Path $repo "managed_components/espressif__esp-dl/dl/base/kernel/dl_conv_loop_common.hpp"
if (-not (Test-Path $target)) { Write-Host "dl_conv_loop_common.hpp not found: $target" -ForegroundColor Red; exit 1 }
$c = (Get-Content -Raw -Path $target) -replace "`r`n", "`n"
if ($c.Contains("QMX_ESPDL_SCRATCH_PSRAM")) { Write-Host "Already patched (esp-dl conv scratch) - nothing to do." -ForegroundColor Green; exit 0 }
$old = @'
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(bytes, MALLOC_CAP_DEFAULT);
'@ -replace "`r`n", "`n"
$new = @'
    // QMX_ESPDL_SCRATCH_PSRAM: PSRAM first, internal RAM only as fallback.
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
'@ -replace "`r`n", "`n"
if (-not $c.Contains($old)) { Write-Host "Stock scratch alloc block not found - esp-dl changed. Patch by hand." -ForegroundColor Red; exit 1 }
[System.IO.File]::WriteAllText($target, $c.Replace($old, $new), (New-Object System.Text.UTF8Encoding $false))
Write-Host "Patched dl_conv_loop_common.hpp: conv scratch prefers PSRAM." -ForegroundColor Green
