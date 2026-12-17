<#
.SYNOPSIS
    Makes esp-dl's Split read ONNX `num_outputs` as a COUNT, not a chunk size.

.DESCRIPTION
    ONNX Split (opset 18): `num_outputs` is the number of outputs; each chunk is
    ceil(size / num_outputs) long. esp-dl 3.3.17 dl_module_split.hpp uses it as
    the chunk LENGTH. The CW model splits a [1,400,128] tensor on axis 2 with
    num_outputs=2 (GLU). esp-dl made 64 chunks of 2 channels, so the following
    depthwise Conv saw 2 channels and logged "Unsupported group=64 (only
    group=1 or depthwise group=2 ...)" (measured on bench1, 2026-12-17).

    Idempotent. Marker: QMX_ESPDL_SPLIT_COUNT.

.HOW TO USE
    powershell -ExecutionPolicy Bypass -File tools/patches/apply_esp_dl_split_num_outputs.ps1
#>
$ErrorActionPreference = "Stop"
$repo   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$target = Join-Path $repo "managed_components/espressif__esp-dl/dl/module/include/dl_module_split.hpp"
if (-not (Test-Path $target)) { Write-Host "dl_module_split.hpp not found: $target" -ForegroundColor Red; exit 1 }
$c = (Get-Content -Raw -Path $target) -replace "`r`n", "`n"
if ($c.Contains("QMX_ESPDL_SPLIT_COUNT")) { Write-Host "Already patched (esp-dl Split count) - nothing to do." -ForegroundColor Green; exit 0 }
$old = @'
            assert(m_num_outputs > 0);
            int output_num = (input_shapes[0][m_axis] + m_num_outputs - 1) / m_num_outputs;
            int last_output_size = input_shapes[0][m_axis] - (output_num - 1) * m_num_outputs;
            std::vector<std::vector<int>> output_shapes(output_num, input_shapes[0]);
            for (int i = 0; i < output_num - 1; i++) {
                output_shapes[i][m_axis] = m_num_outputs;
            }
            output_shapes[output_num - 1][m_axis] = last_output_size;
            return output_shapes;
'@ -replace "`r`n", "`n"
$new = @'
            // QMX_ESPDL_SPLIT_COUNT: ONNX num_outputs is the NUMBER of outputs;
            // chunk = ceil(size / num_outputs). Stock esp-dl used it as the chunk size.
            assert(m_num_outputs > 0);
            int chunk = (input_shapes[0][m_axis] + m_num_outputs - 1) / m_num_outputs;
            int output_num = (input_shapes[0][m_axis] + chunk - 1) / chunk;
            int last_output_size = input_shapes[0][m_axis] - (output_num - 1) * chunk;
            std::vector<std::vector<int>> output_shapes(output_num, input_shapes[0]);
            for (int i = 0; i < output_num - 1; i++) {
                output_shapes[i][m_axis] = chunk;
            }
            output_shapes[output_num - 1][m_axis] = last_output_size;
            return output_shapes;
'@ -replace "`r`n", "`n"
if (-not $c.Contains($old)) { Write-Host "Stock Split block not found - esp-dl changed. Patch by hand." -ForegroundColor Red; exit 1 }
[System.IO.File]::WriteAllText($target, $c.Replace($old, $new), (New-Object System.Text.UTF8Encoding $false))
Write-Host "Patched dl_module_split.hpp: num_outputs is a count." -ForegroundColor Green
