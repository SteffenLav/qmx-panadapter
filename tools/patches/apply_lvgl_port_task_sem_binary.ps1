<#
.SYNOPSIS
    Makes esp_lvgl_port's task_init_mux a binary semaphore, so taskLVGL can
    drop an inherited priority again.

.DESCRIPTION
    Stock esp_lvgl_port (v2.5.0, src/lvgl9/esp_lvgl_port.c) creates
    task_init_mux with xSemaphoreCreateMutex(). lvgl_port_task() takes it at
    start and gives it back only when the task stops - so taskLVGL holds a
    mutex for its whole life.

    FreeRTOS restores a task's base priority only when the task holds NO
    mutexes (xTaskPriorityDisinherit: "Only disinherit if no other mutexes are
    held"; ...AfterTimeout: only when exactly one is held). With
    task_init_mux always held, the count never reaches zero. So the first time
    a higher-priority task waits on lvgl_mux (the display lock) while
    taskLVGL holds it, taskLVGL inherits that priority and KEEPS IT UNTIL
    REBOOT.

    Measured in a field log (2026-11-30) of a USB-audio transmit: WSPR
    bursts 1-5 after a boot clean; from 4207 s every burst had ~230 USB gaps
    of 20-420 ms and some were cut short. The tick sampler showed taskLVGL
    running at effective priority 18/23 (base 4) in every stall, above the UAC
    Host task (boosted to 8 for TX). Log from 13.8 h uptime: 24 of 25 cut.
    An earlier "taskLVGL at p7" reading was the same latch at a lower level.
    apply_lvgl_port_tick_no_mutex.ps1 removed ONE donor (esp_timer, 22); this
    removes the latch, so any donor's boost ends with the frame.

    A binary semaphore has the same take/give semantics here (created given,
    the task takes it, deinit waits for the task to give it) but is not a
    mutex, so it is not counted in uxMutexesHeld.

    lvgl8/ is not patched: this project builds LVGL 9 (dependencies.lock).

    ⚠ This edits managed_components/, which is git-ignored and is WIPED by
    `idf.py fullclean`, a dependency refresh, and the release process's
    `rm -r managed_components/`. Re-run it after any of those.

    Idempotent: running it twice is a no-op.

.HOW TO USE
    powershell -ExecutionPolicy Bypass -File tools/patches/apply_lvgl_port_task_sem_binary.ps1
#>

$ErrorActionPreference = "Stop"

$repo   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$target = Join-Path $repo "managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port.c"

if (-not (Test-Path $target)) {
    Write-Host "esp_lvgl_port.c not found at:" -ForegroundColor Red
    Write-Host "  $target"
    Write-Host "Build once so the component is fetched, then re-run."
    exit 1
}

$content = Get-Content -Raw -Path $target

if ($content -match "PATCHED \(qmx-panadapter, 2026-12-03\) task sem binary") {
    Write-Host "Already patched (LVGL task sem binary) - nothing to do." -ForegroundColor Green
    exit 0
}

$original = @'
    lvgl_port_ctx.task_init_mux = xSemaphoreCreateMutex();
    ESP_GOTO_ON_FALSE(lvgl_port_ctx.task_init_mux, ESP_ERR_NO_MEM, err, TAG, "Create LVGL task sem fail!");
'@

$patched = @'
    /* PATCHED (qmx-panadapter, 2026-12-03) task sem binary.
     * Was xSemaphoreCreateMutex(). taskLVGL holds this for its whole life, and
     * FreeRTOS restores an inherited priority only when the holder has NO
     * mutexes left - so one wait on the display lock by a priority-18/23 task
     * left taskLVGL at 18/23 until reboot, starving USB audio on core 0 (WSPR
     * bursts over USB audio cut, field log 2026-11-30). A binary semaphore is not a
     * mutex and is not counted. See tools/patches/apply_lvgl_port_task_sem_binary.ps1. */
    lvgl_port_ctx.task_init_mux = xSemaphoreCreateBinary();
    ESP_GOTO_ON_FALSE(lvgl_port_ctx.task_init_mux, ESP_ERR_NO_MEM, err, TAG, "Create LVGL task sem fail!");
    xSemaphoreGive(lvgl_port_ctx.task_init_mux);   /* a mutex is created given */
'@

$originalLf = $original -replace "`r`n", "`n"
$contentLf  = $content  -replace "`r`n", "`n"

if (-not $contentLf.Contains($originalLf)) {
    Write-Host "Could not find the stock task_init_mux creation - the component may have changed." -ForegroundColor Red
    Write-Host "Patch by hand and update this script."
    exit 1
}

$patchedLf = $patched -replace "`r`n", "`n"
$result = $contentLf.Replace($originalLf, $patchedLf)
[System.IO.File]::WriteAllText($target, $result, (New-Object System.Text.UTF8Encoding $false))

Write-Host "Patched esp_lvgl_port.c: task_init_mux is a binary semaphore." -ForegroundColor Green
Write-Host "  $target"
