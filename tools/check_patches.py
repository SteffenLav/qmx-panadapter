#!/usr/bin/env python3
"""Fail the build when a standing patch is missing.

WHY THIS EXISTS (TODO #181, written 2026-08-17 the same evening it was needed):

Three patches had silently vanished from `managed_components/` - a git-ignored
directory, so nothing in the repo could show it - and the resulting binary wedged
WiFi within about four minutes of every boot. The symptom is indistinguishable
from a hardware fault: the device stays completely healthy (no reboot, no panic,
audio still streaming) while the C6 co-processor stops answering. It cost an
evening and TWO wrong hypotheses (BLE scanning, then DMA starvation) before anyone
thought to check whether the patches were still applied.

The only thing that had ever said "re-apply them" was the release process. A plain
`idf.py build` would happily produce that broken binary, which is the gap this
closes.

TWO RULES FOR THIS FILE:

  1. The markers below are the SAME strings each apply_*.ps1 script tests for its
     own idempotency. Do not invent a different marker here - if the two ever
     disagree, this check starts lying, and a check that lies about patches is
     worse than no check at all. When a patch script's marker changes, change it
     here in the same commit.

     For the two USB patches that cannot log (#7 and #8) the marker is the
     COUNTER SYMBOL, not a date comment. Those patches turn an abort() into a
     survivable error silently, so a tolerant-but-silent version of them is
     indistinguishable from no patch at all in a diag log - it must not pass this
     check. Testing for the symbol makes "patched" mean "patched AND observable"
     (TODO #189).

  2. Missing patches are an ERROR, never a warning. A warning scrolls past in a
     long IDF build, which is exactly how it would go unnoticed again.

A missing FILE is only a warning: the managed_components tree may legitimately not
be fetched yet on the very first configure, and the IDF-tree patches live outside
this repo entirely (they are per-build-machine, wiped by an IDF reinstall). It is a
present-but-unpatched file that means trouble.
"""

import os
import sys

# (script to run, path relative to what, path, marker, why it matters)
#
# "repo" = this checkout; "idf" = the pinned ESP-IDF install tree.
PATCHES = [
    ("apply_esp_hosted_psram.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/port/include/os_wrapper.h",
     "extra_heap_caps = MALLOC_CAP_SPIRAM",
     "WiFi transport buffers stay in scarce internal DRAM; the device reboots "
     "under QMX+FT8 load when WiFi TX bursts"),

    ("apply_lvgl_port_tick_no_mutex.ps1", "repo",
     "managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port.c",
     "PATCHED (qmx-panadapter, 2026-09-13) tick without mutex",
     "the 2 ms LVGL tick takes a mutex on the esp_timer task (priority 22); "
     "when it collides with a touch read taskLVGL inherits 22 for a whole "
     "redraw and starves USB-CDC, audio and the UAC driver - CAT timeouts and "
     "lost audio whenever the manual or an overlay opens"),

    ("apply_lvgl_port_task_sem_binary.ps1", "repo",
     "managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port.c",
     "PATCHED (qmx-panadapter, 2026-12-03) task sem binary",
     "taskLVGL holds task_init_mux (a mutex) for life, so FreeRTOS never "
     "drops a priority it inherits on the display lock: one wait by a "
     "priority-18/23 task leaves taskLVGL there until reboot, starving USB "
     "audio/CDC on core 0 (WSPR bursts over USB audio cut, 2026-11-30)"),

    ("apply_lv_event_chain_guard.ps1", "repo",
     "managed_components/lvgl__lvgl/src/misc/lv_event.c",
     "qmx_lv_event_chain_bad",
     "LVGL walks its in-flight event chain on EVERY object destruction; a "
     "corrupt link takes a Load access fault and reboots the device, and the "
     "marker is the COUNTER symbol because a silent tolerant patch is "
     "indistinguishable from a missing one (#189/#329)"),

    # apply_helix_hot_buffers_psram.ps1 was HERE and is deliberately gone.
    # The web radio's MP3 decoder was swapped from chmorgan/esp-libhelix-mp3
    # to the vendored CC0 minimp3 on 2026-11-18 (a licence fix: Helix is RPSL
    # 1.0, GPL-incompatible). With the library gone the patch had nothing to
    # patch, so it was deleted in the same commit as the swap rather than left
    # to rot - a standing patch for a library that is not there is exactly the
    # duplicate-that-outlives-its-reason this project keeps getting bitten by.
    # minimp3 needs no patch: it is in the tree, so its one local
    # modification is just source, and managed_components/ cannot wipe it.

    ("apply_esp_hosted_sdio_recovery.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c",
     "SDIO RX oversize",
     "an oversized SDIO pending-byte delta livelocks the link: WiFi dies within "
     "minutes and every RPC times out forever (reboot is the only way out)"),

    # Same FILE as the row above, different marker. sdio_drv.c now carries
    # several of our fixes and one apply script restores all of them, so a row
    # per marker is the only way a partially-restored copy shows up as missing.
    ("apply_esp_hosted_sdio_recovery.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c",
     "QMX_SDIO_INIT_FAIL_TOLERANT",
     "a failed SDIO card init RETURNS from a FreeRTOS task function, executing "
     "a ret to address 0 - the device reboots (MEPC=0, RA=0) instead of simply "
     "losing WiFi, and that warm reset also wedges the attached QMX (#74)"),

    ("apply_esp_hosted_sdio_rxbuf_tolerant.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c",
     "QMX_PANADAPTER_SDIO_RXBUF_TOLERANT",
     "sdio_read_task() abort()s the device when its RX buffer pool is "
     "momentarily exhausted under load - observed at ~97 minutes of uptime "
     "with WiFi + MQTT self-spotting running"),

    ("apply_esp_hosted_sdio_copypayload_tolerant.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c",
     "QMX_PANADAPTER_SDIO_COPYPAYLOAD_TOLERANT",
     "sdio_process_rx_task() abort()s the device when _h_malloc() fails for a "
     "WiFi/BT RX packet's payload copy - observed on bench1 after a 14+ hour "
     "WSPR soak, at the tail of a PSRAM/internal-RAM pressure cascade (T152)"),

    ("apply_esp_hosted_sdio_write_avail_tolerant.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c",
     "QMX_SDIO_WRITE_AVAIL_TOLERANT",
     "sdio_is_write_buffer_available() gave the slave two back-to-back chances "
     "and then REBOOTED the device - a deliberate restart, so no crash record, "
     "and a warm reset with the radio attached wedges the QMX (#74)"),

    ("apply_esp_hosted_rpc_orphan_resp.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/rpc/core/rpc_core.c",
     "QMX_RPC_DROP_UNCLAIMED_RESP",
     "an RPC response whose waiter has timed out is queued with nothing left "
     "to dequeue it; rpc_rx_q holds THREE, and the third orphan makes the RX "
     "thread block on itself for ever - the permanent 0x126-times-out wedge"),

    # Layered on the orphan patch above - it edits that script's output, and
    # refuses to run before it. Alphabetical order already runs them this way.
    ("apply_esp_hosted_rpc_table_lock.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/rpc/core/rpc_core.c",
     "QMX_RPC_TABLE_LOCK",
     "sync_rsp_table[] and the uid counter are read and written by every task "
     "that makes a synchronous RPC, with no lock; two tasks claiming the same "
     "slot frees a semaphore the other is about to block on - the "
     "spinlock_acquire assert on httpd, 2026-10-28, and the tlsf_free assert "
     "on sdio_process_rx, 2026-10-24, are the same race from both ends"),

    ("apply_esp_hosted_rpc_table_lock.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/rpc/slaveif/rpc_slave_if.h",
     "QMX_RPC_TABLE_LOCK",
     "rpc_rx_q held 3 while 5 sync requests may be in flight; the RX thread "
     "holds the table lock across its enqueue, so a full queue would stall "
     "every other RPC for the enqueue timeout"),

    # Layered on the assert-tolerant patch below, which replaces os_wrapper.c
    # wholesale - the script refuses to run before it.
    ("apply_esp_hosted_task_stacks.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/port/src/os_wrapper.c",
     "QMX_HOSTED_TASK_STACKS",
     "esp_hosted hardcodes six 5 KB task stacks in internal DMA-capable RAM; "
     "sized to measured use and the RPC pair moved to PSRAM, ~15 KB back to "
     "the pool whose exhaustion crashed the device 2026-09-11"),

    ("apply_esp_hosted_sdio_sendbuf_tolerant.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c",
     "QMX_SDIO_SENDBUF_TOLERANT",
     "sdio_write_task() abort()s the device when a send buffer cannot be "
     "allocated, with the drop path one line below - captured 2026-09-11 at "
     "24 min, after a boot that started with the DMA pool at 99 bytes"),

    ("apply_esp_hosted_assert_tolerant.ps1", "repo",
     "managed_components/espressif__esp_hosted/host/port/src/os_wrapper.c",
     "QMX_PANADAPTER_ASSERT_TOLERANT_PATCH_MARKER",
     "esp_hosted abort()s the device when handed a NULL semaphore - the correct "
     "return was already beside the assert. Field-captured 2026-08-25 from the "
     "1 Hz WiFi poll, and the warm reset wedged the QMX with it (#74)"),

    ("apply_cdc_acm_close_tolerant.ps1", "repo",
     "managed_components/espressif__usb_host_cdc_acm/cdc_acm_host.c",
     "PATCHED (qmx-panadapter, 2026-08-16)",
     "closing a CDC interface while a URB is in flight abort()s the device, i.e. "
     "a reboot on a busy port"),

    ("apply_esp_dl_split_num_outputs.ps1", "repo",
     "managed_components/espressif__esp-dl/dl/module/include/dl_module_split.hpp",
     "QMX_ESPDL_SPLIT_COUNT",
     "esp-dl reads ONNX Split num_outputs as a chunk size: the CW model's GLU "
     "split makes 2-channel chunks and the depthwise Conv refuses to run"),

    ("apply_esp_dl_conv_scratch_psram.ps1", "repo",
     "managed_components/espressif__esp-dl/dl/base/kernel/dl_conv_loop_common.hpp",
     "QMX_ESPDL_SCRATCH_PSRAM",
     "esp-dl conv scratch took internal RAM first; internal RAM is at 10-19 KB "
     "free, so a model run starved other tasks"),

    ("apply_esp_dl_softmax_c.ps1", "repo",
     "managed_components/espressif__esp-dl/dl/base/dl_base_attention_softmax.hpp",
     "QMX_ESPDL_SOFTMAX_C",
     "esp-dl's PIE softmax row kernel returns 0 on ESP32-P4 v1.3: the "
     "Attention output of the CW model is all zero"),

    ("apply_cdc_acm_in_error_rearm.ps1", "repo",
     "managed_components/espressif__usb_host_cdc_acm/cdc_acm_host.c",
     "QMX_CDC_IN_ERROR_REARM",
     "after one USB transfer error the driver never polls the CAT IN pipe "
     "again: every radio reply is lost until the link is torn down - 48 of "
     "50 WSPR bursts, 2026-12-06"),

    ("apply_hcd_bulk_error_recovery.ps1", "idf",
     "components/usb/hcd_dwc.c",
     "PATCHED (qmx-panadapter, 2026-07-16)",
     "a transient USB bulk error abort()s the device instead of being retried"),

    # NOTE hcd_dwc.c carries THREE of our patches - #4 above, #8 and #9 here -
    # with separate markers. Applying one does not apply the others, so each
    # needs its own row: do not collapse them into one check on the filename.
    ("apply_hcd_buffer_parse_error_tolerant.ps1", "idf",
     "components/usb/hcd_dwc.c",
     "g_qmx_usb_pipe_event_unexpected",
     "a failed URB carrying a pipe event the error parser thinks impossible "
     "abort()s the device - observed at 7h into a healthy session, and that warm "
     "reset then left the QMX unable to re-enumerate for the rest of the night"),

    ("apply_hcd_buffer_parse_no_urb_tolerant.ps1", "idf",
     "components/usb/hcd_dwc.c",
     "g_qmx_usb_buffer_parse_no_urb",
     "a DMA buffer reaching the parser with no URB attached assert()s and reboots "
     "the device - observed when the operator restarted the QMX, and that warm "
     "reset takes the radio down with it (#74)"),

    ("apply_hub_recover_tolerant.ps1", "idf",
     "components/usb/hub.c",
     "PATCHED (qmx-panadapter, 2026-08-03)",
     "a root-port recover that races the hub FSM abort()s the device"),

    ("apply_hub_root_gone_tolerant.ps1", "idf",
     "components/usb/hub.c",
     "PATCHED (qmx-panadapter, T182)",
     "a device unplugged after it was already freed abort()s the device "
     "(T182, hub.c:435 dev_tree_node_dev_gone NOT_FOUND; upstream esp-usb fix)"),

    ("apply_usb_host_stale_ep_error_tolerant.ps1", "idf",
     "components/usb/usb_host.c",
     "g_qmx_usb_stale_ep_error",
     "an endpoint error handled after the CDC IN re-arm already cleared the pipe "
     "abort()s the device (test build 27, 2026-12-07)"),

    ("apply_usb_dwc_hal_chan_error_tolerant.ps1", "idf",
     "components/hal/usb_dwc_hal.c",
     "g_qmx_usb_chan_err_no_halt",
     "a USB channel error arriving without the halt bit abort()s the device - and "
     "that warm reset then leaves the QMX unable to re-enumerate for hours"),

    ("apply_httpd_ws_dead_socket_close.ps1", "idf",
     "components/esp_http_server/src/httpd_ws.c",
     "QMX PATCH #9: dead WS socket must close, not spin",
     "a websocket whose socket dies is marked closed but never closed, so httpd "
     "spins on recv at ~158/s and starves fft_task - the audio ring overflows and "
     "FT8 decodes nothing until something else frees the socket"),

    ("apply_fatfs_exfat.ps1", "idf",
     "components/fatfs/src/ffconf.h",
     "#define FF_FS_EXFAT\t1",
     "microSD cards larger than 32 GB (exFAT) will not mount"),

    ("apply_fatfs_dma_aligned_alloc.ps1", "idf",
     "components/fatfs/port/freertos/ffsystem.c",
     "QMX_FF_MEMALLOC_DMA_ALIGNED",
     "FatFs hands the SDMMC driver an unaligned sector window, so EVERY "
     "metadata read (stat/readdir/opendir/f_open) takes the bounce path and "
     "allocates a 512 B MALLOC_CAP_DMA block per sector; once the DMA pool is "
     "low that fails and the card reads back as empty or 'file not found' "
     "while it is perfectly healthy (Randy N4OPI, v1.16.11)"),

    ("apply_mqtt_client_psram_task.ps1", "idf",
     "components/mqtt/esp-mqtt/mqtt_client.c",
     "PATCHED (qmx-panadapter, 2026-09-10)",
     "esp_mqtt_client_start() always allocated its task stack from internal "
     "RAM with no PSRAM option; on this board that RAM is chronically tight "
     "after WiFi bring-up and the allocation failed outright, silently "
     "killing live PSK Reporter self-spotting (net/pskr_self.c) for the "
     "whole session"),

    # Same FILE as the row above, different marker - mqtt_client.c now carries
    # two of our fixes and one apply script does not apply the other.
    ("apply_mqtt_event_loop_create_checked.ps1", "idf",
     "components/mqtt/esp-mqtt/mqtt_client.c",
     "QMX_MQTT_EVENT_LOOP_CREATE_CHECKED",
     "esp_mqtt_client_init() never checked esp_event_loop_create()'s return "
     "value; under the same boot-time memory pressure it returns a non-NULL "
     "client with event_loop_handle left NULL, and the first "
     "esp_mqtt_client_register_event() call asserts - crash-reboot-crash loop, "
     "captured 2026-09-20 task pskr_self at 22.6 s of uptime"),

    ("apply_lwip_thread_sem_retry.ps1", "idf",
     "components/lwip/port/freertos/sys_arch.c",
     "QMX_LWIP_THREAD_SEM_RETRY",
     "sys_thread_sem_init() gave up after one allocation attempt and lwIP's "
     "own netconn API dereferences its NULL return with no check - a "
     "transient boot-time allocation failure becomes a Load access fault, "
     "captured 2026-09-20 task tiT at 15.9 s of uptime"),

    ("apply_newlib_lock_init_retry.ps1", "idf",
     "components/newlib/locks.c",
     "QMX_NEWLIB_LOCK_INIT_RETRY",
     "lock_init_generic() made one attempt at a task's first lock-needing "
     "C-library call and abort()ed on failure (#317's general diagnosis, "
     "never fully fixed) - reproduced TWICE MORE 2026-09-20 on two "
     "different, unremarkable tasks (diag_persist, spots) in the same "
     "boot-time memory trough"),

    ("apply_lvgl_port_task_psram.ps1", "repo",
     "managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port.c",
     "QMX_LVGL_PORT_TASK_PSRAM",
     "taskLVGL's 17,408 B stack was the single biggest task stack still in "
     "internal RAM (dma_owners.c, 2026-09-20 rx-audio session) against a "
     "MALLOC_CAP_DMA pool confirmed flat at ~8-12 KB free for the whole of a "
     "10-minute session - not a leak, a fixed ceiling"),
]


def marker_present(path, marker):
    """Substring test, whitespace-insensitive so a tab/space difference in a
    #define cannot produce a false alarm."""
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()
    except OSError:
        return None                      # unreadable == treat as absent-file
    squash = " ".join(text.split())
    return " ".join(marker.split()) in squash


def stale_component_objects(repo, build_dir):
    """Objects in <build>/esp-idf/<component> that are OLDER than the
    managed_components/<component> folder they were compiled from.

    2026-12-06: main moved usb_host_cdc_acm 2.4.0 -> 2.4.1 by deleting the
    folder and re-fetching. The component manager writes the files with the
    ARCHIVE's timestamps (2026-09-04), older than the 2.4.0 objects, so ninja
    rebuilt only cdc_acm_host.c (the standing patch had touched it). The other
    three objects stayed 2.4.0. 2.4.1 adds a bool to struct cdc_dev_s, so the
    stale cdc_host_acm_compliant.c read notif.intf_desc 4 bytes off, sent
    SET_LINE_CODING with a garbage wIndex, and the QMX STALLed every one:
    no CAT at all, 398 STALLs over three enumerations on bench1. A source
    timestamp cannot be trusted after a re-fetch; the folder's creation
    time can."""
    mc = os.path.join(repo, "managed_components")
    out = []
    if not build_dir or not os.path.isdir(mc):
        return out
    for name in sorted(os.listdir(mc)):
        cdir = os.path.join(mc, name)
        odir = os.path.join(build_dir, "esp-idf", name)
        if not os.path.isdir(cdir) or not os.path.isdir(odir):
            continue
        st = os.stat(cdir)
        created = getattr(st, "st_birthtime", st.st_ctime)   # ctime = creation on Windows
        old = 0
        for dp, _, files in os.walk(odir):
            for f in files:
                if f.endswith(".obj") or f.endswith(".o"):
                    if os.path.getmtime(os.path.join(dp, f)) < created:
                        old += 1
        if old:
            out.append((name, old, odir))
    return out


def main():
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    idf = os.environ.get("IDF_PATH", "")

    build_dir = ""
    if "--build-dir" in sys.argv:
        build_dir = sys.argv[sys.argv.index("--build-dir") + 1]
    stale = stale_component_objects(repo, build_dir)
    if stale:
        print("")
        print("=" * 78)
        print("check_patches: %d COMPONENT(S) HAVE OBJECTS OLDER THAN THEIR SOURCE FOLDER"
              " - refusing to build" % len(stale))
        print("=" * 78)
        for name, n, odir in stale:
            print("  %s: %d object(s) predate the re-fetch" % (name, n))
            print("     fix: delete %s and build again" % odir)
        print("")
        print("  A re-fetched component keeps its archive timestamps, so ninja does")
        print("  not recompile it. A version change then links old and new objects")
        print("  together (cdc_acm 2.4.1, 2026-12-06: QMX CAT dead).")
        print("")
        return 1

    missing, absent = [], []
    for script, root, rel, marker, why in PATCHES:
        base = repo if root == "repo" else idf
        if not base:
            absent.append((script, rel, "IDF_PATH is not set"))
            continue
        path = os.path.join(base, rel.replace("/", os.sep))
        if not os.path.isfile(path):
            absent.append((script, rel, "file not present"))
            continue
        if not marker_present(path, marker):
            missing.append((script, rel, why))

    for script, rel, note in absent:
        print("check_patches: SKIP %s (%s) - %s" % (rel, script, note))

    # A patch that could not be CHECKED is not a patch known to be present.
    #
    # This used to print every skip and then still say "all 25 standing patches
    # present" and return 0. Seen twice on 2026-10-10: 12 of the 25 skipped for
    # a missing IDF_PATH and the summary still read as a clean pass, which is
    # the worst possible output - it is the exact reassurance the caller asked
    # for, with none of the checking behind it.
    #
    # An unset IDF_PATH is therefore FATAL rather than a skip. It is never a
    # legitimate state for this check: the IDF-tree patches are over a third of
    # the list, and a release re-fetches managed_components/, which is the one
    # time a component upgrade can break a standing patch.
    no_idf = [a for a in absent if a[2] == "IDF_PATH is not set"]
    if no_idf:
        print("")
        print("=" * 78)
        print("check_patches: CANNOT CHECK %d OF %d PATCHES - IDF_PATH is not set"
              % (len(no_idf), len(PATCHES)))
        print("=" * 78)
        print("")
        print("  This is NOT a pass. Those patches were not looked at.")
        print("  Activate ESP-IDF first, then re-run:")
        print("")
        print("    & \"C:/esp/v5.4.4/esp-idf/export.ps1\" | Out-Null")
        print("    python tools/check_patches.py")
        print("")
        print("  On a fresh non-interactive shell, prepend the IDF venv to PATH")
        print("  before export.ps1 or `python` resolves to the Store stub.")
        print("")
        return 2

    if missing:
        print("")
        print("=" * 78)
        print("check_patches: %d STANDING PATCH(ES) MISSING - refusing to build" % len(missing))
        print("=" * 78)
        for script, rel, why in missing:
            print("")
            print("  %s" % rel)
            print("     consequence : %s" % why)
            print("     fix         : powershell -File tools/patches/%s" % script)
        print("")
        print("  These live outside version control (managed_components/ is git-ignored;")
        print("  the IDF-tree ones are per-build-machine), so a clean fetch, an")
        print("  `idf.py fullclean`, a dependency refresh or an IDF reinstall silently")
        print("  removes them. The resulting binary looks fine and then fails on")
        print("  hardware in a way that reads as a hardware fault - see TODO #180.")
        print("")
        return 1

    # Report what was VERIFIED, never the size of the list. The old line said
    # "all %d standing patches present" % len(PATCHES) - the TOTAL - so skipped
    # entries were silently counted as verified.
    checked = len(PATCHES) - len(absent)
    if absent:
        print("check_patches: %d of %d standing patches verified present; "
              "%d NOT CHECKED (listed above)" % (checked, len(PATCHES), len(absent)))
        print("check_patches: treat this as INCOMPLETE, not as a pass.")
        return 1

    print("check_patches: all %d standing patches verified present" % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
