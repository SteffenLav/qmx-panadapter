<#
.SYNOPSIS
    Stops the ESP-IDF USB host library abort()ing when it handles an endpoint
    error event for a pipe that is already recovered.

.DESCRIPTION
    ESP-IDF v5.4.4 usb_host.c, _handle_pending_ep() (runs in the client task,
    here "USB-CDC"):

        case USBH_EP_EVENT_ERROR_...:
            ESP_ERROR_CHECK(usbh_ep_command(..., USBH_EP_CMD_FLUSH));

    The flush returns ESP_ERR_INVALID_STATE when the pipe is not HALTED.

    apply_cdc_acm_in_error_rearm.ps1 makes that possible: its callback clears
    the pipe and submits IN again from inside the dequeue loop. If the new
    transfer fails before the loop ends, the loop dequeues it too, and the
    second callback clears the pipe again. The error event queued for the
    second failure is then handled for an ACTIVE pipe, and the check aborts.

    Evidence: Mark N8MH, test build 27, 2026-12-07 about 06:26 UTC:
    abort() in _esp_error_check_failed, task USB-CDC, after 7.4 h. The record
    does not hold the caller of the check, so this call site is inferred (it
    is the one such check on that task's run-time path), NOT proven.

    The patch: on ESP_ERR_INVALID_STATE count it and continue to the dequeue.
    Any other error still aborts.

    Edits the pinned IDF install (NOT the project tree). Idempotent.

.HOW TO USE
    powershell -ExecutionPolicy Bypass -File tools/patches/apply_usb_host_stale_ep_error_tolerant.ps1
#>

$ErrorActionPreference = "Stop"

if (-not $env:IDF_PATH) {
    Write-Host "IDF_PATH not set - run this from an activated ESP-IDF environment." -ForegroundColor Red
    exit 1
}

$target = Join-Path $env:IDF_PATH "components/usb/usb_host.c"
if (-not (Test-Path $target)) {
    Write-Host "usb_host.c not found at:" -ForegroundColor Red
    Write-Host "  $target"
    exit 1
}

$content = Get-Content -Raw -Path $target

if ($content -match "g_qmx_usb_stale_ep_error") {
    Write-Host "Already patched (stale endpoint error tolerance) - nothing to do." -ForegroundColor Green
    exit 0
}

$original = @'
            ESP_ERROR_CHECK(usbh_ep_command(ep_wrap->constant.ep_hdl, USBH_EP_CMD_FLUSH));
            // All URBs in this pipe are now retired
'@

$patched = @'
            // PATCHED (qmx-panadapter): the client may already have cleared
            // this pipe from a transfer callback (CDC IN re-arm), so the
            // event is stale and the flush is refused. See
            // tools/patches/apply_usb_host_stale_ep_error_tolerant.ps1.
            {
                const esp_err_t flush_ret = usbh_ep_command(ep_wrap->constant.ep_hdl, USBH_EP_CMD_FLUSH);
                if (flush_ret == ESP_ERR_INVALID_STATE) {
                    extern volatile uint32_t g_qmx_usb_stale_ep_error;
                    g_qmx_usb_stale_ep_error++;
                } else {
                    ESP_ERROR_CHECK(flush_ret);
                }
            }
            // All URBs in this pipe are now retired
'@

$originalLf = $original -replace "`r`n", "`n"
$contentLf  = $content  -replace "`r`n", "`n"

if (-not $contentLf.Contains($originalLf)) {
    Write-Host "Could not find the stock endpoint flush in _handle_pending_ep() - usb_host.c may have changed." -ForegroundColor Red
    Write-Host "Patch by hand and update this script."
    exit 1
}

$patchedLf = $patched -replace "`r`n", "`n"
$result = $contentLf.Replace($originalLf, $patchedLf)
[System.IO.File]::WriteAllText($target, $result, (New-Object System.Text.UTF8Encoding $false))

Write-Host "Patched usb_host.c: stale endpoint error tolerance." -ForegroundColor Green
Write-Host "  $target"
