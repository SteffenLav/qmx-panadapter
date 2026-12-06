<#
.SYNOPSIS
    Re-arms the CDC-ACM bulk IN poll after a transfer error, so one USB bit
    error no longer kills CAT receive until the link is torn down.

.DESCRIPTION
    Stock cdc_acm_host.c in_xfer_cb():

        if (!cdc_acm_is_transfer_completed(transfer)) {
            return;
        }

    On USB_TRANSFER_STATUS_ERROR (and TIMED_OUT, OVERFLOW, SKIPPED) the driver
    reports CDC_ACM_HOST_ERROR and RETURNS. It never submits the IN poll
    again, and the HCD has left the pipe HALTED. From that moment the host
    reads nothing from the radio. Writes still succeed, because OUT is a
    separate pipe.

    Measured in Mark N8MH's logs (2026-12-06, 14:17 diag): 48 WSPR
    key-downs logged "CDC-ACM error: 1", each with one channel-error
    interrupt (patch #7 counter +1). After each one:
      - every CAT reply was lost for the whole 110 s burst;
      - the three Q9 1; confirmations after the burst went unanswered;
      - 5 s later the poll watchdog tore the link down and reopened it;
      - on reopen the THREE queued "Q91" replies arrived at once.
    The last point proves the radio answered and the bytes sat in its IN
    FIFO: the receive path on OUR side was dead. The same symptom was caught
    on a QMX on 2026-09-07 (cat.c handle_cdc_event) and was never explained.

    The patch, for those four statuses only:
      1. halt (a no-op on the already-halted pipe), flush and clear the IN
         endpoint, which returns the pipe to ACTIVE;
      2. resets the IN transfer and submits the poll again.
    STALL is left alone: it needs CLEAR_FEATURE to the device as well, and
    the cat.c watchdog still covers it. NO_DEVICE and CANCELED are not errors.

    Bounded: at most 5 re-arms in any 10 s window. A pipe that errors on every
    transfer then stays down and the cat.c watchdog reconnects, exactly as
    before. g_qmx_cdc_in_rearm / g_qmx_cdc_in_rearm_failed count both
    outcomes; usb_patch_counters_report() logs them.

    Residual risk, stated: patch #7 lets an error arrive WITHOUT the channel
    halted bit. If that case occurs here, the HW channel may still be enabled
    when it is reused. The old behaviour in that case was a dead CAT receive
    and a reconnect; the bound above keeps the new behaviour no worse.

    ⚠ Edits managed_components/, which `idf.py fullclean`, a dependency
    refresh and the release's `rm -r managed_components/` wipe. Re-run with
    the other apply_*.ps1 scripts; tools/check_patches.py refuses a build
    without it.

    Idempotent: running it twice is a no-op.

.HOW TO USE
    powershell -ExecutionPolicy Bypass -File tools/patches/apply_cdc_acm_in_error_rearm.ps1
#>

$ErrorActionPreference = "Stop"

$repo   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$target = Join-Path $repo "managed_components/espressif__usb_host_cdc_acm/cdc_acm_host.c"

if (-not (Test-Path $target)) {
    Write-Host "cdc_acm_host.c not found at:" -ForegroundColor Red
    Write-Host "  $target"
    Write-Host "Build once so the component is fetched, then re-run."
    exit 1
}

$content = Get-Content -Raw -Path $target

if ($content -match "QMX_CDC_IN_ERROR_REARM") {
    Write-Host "Already patched (CDC IN re-arm after error) - nothing to do." -ForegroundColor Green
    exit 0
}

$original = @'
    ESP_LOGD(TAG, "in xfer cb");
    cdc_dev_t *cdc_dev = (cdc_dev_t *)transfer->context;
    cdc_dev->data.in_polling = false;

    if (!cdc_acm_is_transfer_completed(transfer)) {
        return;
    }
'@

$patched = @'
    ESP_LOGD(TAG, "in xfer cb");
    cdc_dev_t *cdc_dev = (cdc_dev_t *)transfer->context;
    cdc_dev->data.in_polling = false;

    if (!cdc_acm_is_transfer_completed(transfer)) {
        // QMX_CDC_IN_ERROR_REARM (qmx-panadapter, 2026-12-06): stock code
        // returned here and never polled IN again, so one bus error ended
        // CAT receive until the app tore the link down. The radio's replies
        // sat in its FIFO (Mark N8MH's radio: 3 queued Q91 read at reopen).
        // Return the halted pipe to ACTIVE and poll again, at most 5 times
        // in 10 s. See tools/patches/apply_cdc_acm_in_error_rearm.ps1.
        if (transfer->status == USB_TRANSFER_STATUS_ERROR ||
                transfer->status == USB_TRANSFER_STATUS_TIMED_OUT ||
                transfer->status == USB_TRANSFER_STATUS_OVERFLOW ||
                transfer->status == USB_TRANSFER_STATUS_SKIPPED) {
            extern volatile uint32_t g_qmx_cdc_in_rearm;
            extern volatile uint32_t g_qmx_cdc_in_rearm_failed;
            static TickType_t s_window_start;
            static int s_in_window;
            const TickType_t now = xTaskGetTickCount();
            if ((TickType_t)(now - s_window_start) > pdMS_TO_TICKS(10000)) {
                s_window_start = now;
                s_in_window = 0;
            }
            esp_err_t e = ESP_FAIL;
            if (++s_in_window <= 5) {
                const uint8_t ep = transfer->bEndpointAddress;
                e = usb_host_endpoint_halt(cdc_dev->dev_hdl, ep);
                if (e == ESP_OK) {
                    e = usb_host_endpoint_flush(cdc_dev->dev_hdl, ep);
                }
                if (e == ESP_OK) {
                    e = usb_host_endpoint_clear(cdc_dev->dev_hdl, ep);
                }
                if (e == ESP_OK) {
                    cdc_acm_reset_in_transfer(cdc_dev);
                    e = cdc_acm_submit_poll(cdc_dev->data.in_xfer, &cdc_dev->data.in_polling, "BULK IN");
                }
            }
            if (e == ESP_OK) {
                g_qmx_cdc_in_rearm++;
            } else {
                g_qmx_cdc_in_rearm_failed++;
            }
        }
        return;
    }
'@

# Normalize line endings for the match (the component tree uses LF)
$originalLf = $original -replace "`r`n", "`n"
$contentLf  = $content  -replace "`r`n", "`n"

if (-not $contentLf.Contains($originalLf)) {
    Write-Host "Could not find the stock in_xfer_cb() error return - the component may have changed." -ForegroundColor Red
    Write-Host "Patch by hand and update this script."
    exit 1
}

$patchedLf = $patched -replace "`r`n", "`n"
$result = $contentLf.Replace($originalLf, $patchedLf)
[System.IO.File]::WriteAllText($target, $result, (New-Object System.Text.UTF8Encoding $false))

Write-Host "Patched cdc_acm_host.c: the bulk IN poll is re-armed after a transfer error." -ForegroundColor Green
Write-Host "  $target"
