<#
.SYNOPSIS
    Replaces esp-dl's PIE assembly attention softmax row with the same maths in C.

.DESCRIPTION
    dl_esp32p4_s8_attention_exp_lut_shift() returns 0 on the ESP32-P4 (rev v1.3)
    and writes e[] = 0, so every Attention row sums to 0 and the attention
    output is 0. Measured on bench1, 2026-12-17: dots 5538 / max 5538 gave
    sum 0, for an internal and for a PSRAM buffer. The QK and PV assembly
    kernels were compared with C on the device and are exact. Only this one
    kernel is replaced. The loop covers all 64 slots: t >= tile_n gives 0.

    Idempotent. Marker: QMX_ESPDL_SOFTMAX_C.

.HOW TO USE
    powershell -ExecutionPolicy Bypass -File tools/patches/apply_esp_dl_softmax_c.ps1
#>
$ErrorActionPreference = "Stop"
$repo   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$target = Join-Path $repo "managed_components/espressif__esp-dl/dl/base/dl_base_attention_softmax.hpp"
if (-not (Test-Path $target)) { Write-Host "dl_base_attention_softmax.hpp not found: $target" -ForegroundColor Red; exit 1 }
$c = (Get-Content -Raw -Path $target) -replace "`r`n", "`n"
if ($c.Contains("QMX_ESPDL_SOFTMAX_C")) { Write-Host "Already patched (esp-dl softmax C) - nothing to do." -ForegroundColor Green; exit 0 }
$old = @'
    int32_t e_sum = dl_esp32p4_s8_attention_exp_lut_shift(quantized_exp_scores,
                                                          dots,
                                                          tile_n,
                                                          new_max,
                                                          int8_exp_lut.sat,
                                                          int8_exp_lut.shift,
                                                          int8_exp_lut.table,
                                                          exp_scratch);
'@ -replace "`r`n", "`n"
$new = @'
    /* QMX_ESPDL_SOFTMAX_C: the PIE asm dl_esp32p4_s8_attention_exp_lut_shift returns 0 on ESP32-P4 rev v1.3
     * (measured: dots 5538 max 5538, internal and PSRAM buffers, sum 0, e[]=0). Same maths in C. */
    int32_t e_sum = 0;
    (void)exp_scratch;
    for (int t = 0; t < 64; ++t) {
        int32_t qv = 0;
        if (t < tile_n) {
            int32_t diff = new_max - dots[t];
            if (diff < 0) diff = 0;
            if (diff > int8_exp_lut.sat) diff = int8_exp_lut.sat;
            qv = int8_exp_lut.table[diff >> int8_exp_lut.shift];
        }
        quantized_exp_scores[t] = static_cast<int8_t>(qv);
        e_sum += qv;
    }
'@ -replace "`r`n", "`n"
if (-not $c.Contains($old)) { Write-Host "Stock softmax block not found - esp-dl changed. Patch by hand." -ForegroundColor Red; exit 1 }
[System.IO.File]::WriteAllText($target, $c.Replace($old, $new), (New-Object System.Text.UTF8Encoding $false))
Write-Host "Patched dl_base_attention_softmax.hpp: softmax row in C." -ForegroundColor Green
