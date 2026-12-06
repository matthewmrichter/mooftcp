/* mt_drv.c - the .IPP driver: boot (called once by the INIT), the five Device Manager entries,
 * the gate callbacks and the mt_os.h services that call application code.
 *
 * Code layout (mac/moof/moof.r): the DRVR resource is a 48-byte header + entry stubs written in
 * Rez, followed by this flat Retro68 code block; mt_drv_stubs.s holds `_start`, the dispatcher
 * the stubs reach (selector in D0), and the routines that call completion routines and ASRs.
 * The INIT (mac/init/mt_init.c) detaches and locks the DRVR resource in the system heap and calls
 * the boot stub, which relocates the code in place (it never moves again); mt_drv_boot allocates
 * everything, and installs the driver in the unit table as a pointer-based driver (refnum -49).
 *
 * Boot order (binding): stack (mt_pb_init) -> gate (mt_gate_init, mt_os_mac_set_gate) -> timer
 * -> unit table. The first OpenDriver(".IPP") then opens .ENET0 (frames may arrive from there on),
 * applies the configuration and arms the timer (link_up: .ENET0 cannot run at INIT time).
 *
 * Control entry: the PB (and any PB queued behind it) is taken off the driver queue here; the
 * rest (routing, queued and refused PBs, goodbye, KillIO, the mt_pb.h result contract) is
 * mt_pb_entry.c, host-tested. */
#include <string.h>
#include "mt_pb.h"
#include "mt_gate.h"
#include "mt_enet.h"
#include "mt_timer.h"
#include "mt_os_mac.h"
#include "mt_cfg.h"
#include "mt_drv.h"
#include "mt_drv_logic.h"
#include "mt_pb_entry.h"
#include "mt_drv_mac.h"

#pragma GCC diagnostic ignored "-Warray-bounds"   /* low-memory globals */
#define LM_CURRENT_A5 (*(volatile uint32_t *)0x904)
#define LM_TICKS      (*(volatile uint32_t *)0x16A)

/* mt_drv_stubs.s */
extern void mt_drv_call_completion(uint32_t proc, void *pb, uint32_t a5);
extern void mt_drv_call_asr_tcp(uint32_t proc, uint32_t a5, uint32_t stream, uint32_t ev,
                                uint32_t user, uint32_t reason, uint32_t icmp);
extern void mt_drv_call_asr_udp(uint32_t proc, uint32_t a5, uint32_t stream, uint32_t ev,
                                uint32_t user, uint32_t icmp);

static MtRes *g_res;               /* the one resident block (system heap) */

MtRes *mt_drv_res(void) { return g_res; }

/* ---- small helpers ---- */

static inline int sr_irq(void) {
    uint16_t sr;
    __asm__ volatile("move.w %%sr,%0" : "=d"(sr));
    return (sr & 0x0700u) != 0;
}

static uint32_t stashed_a5(const MtAnyPb *pb) {
    uint32_t a5 = mt_entry_stashed_a5(pb);
    return a5 ? a5 : LM_CURRENT_A5;
}

/* ---- mt_os.h: calls into application code (glue side: mt_pb.c) ---- */

MacPtr32 mt_os_a5(void) { return LM_CURRENT_A5; }

void mt_os_complete(MtAnyPb *pb, int16_t err) {
    MacPtr32 proc;
    pb->hdr.ioResult = err;              /* final before the routine runs (matrix 150) */
    mt_os_stack_mark();
    proc = pb->hdr.ioCompletion;
    if (proc) mt_drv_call_completion(proc, pb, stashed_a5(pb));
}

void mt_os_asr(const MtStreamAsr *a, uint16_t event, uint16_t reason, MacPtr32 icmp) {
    uint32_t a5 = a->a5 ? a->a5 : LM_CURRENT_A5;
    mt_os_stack_mark();
    if (a->kind == MT_ASR_UDP)
        mt_drv_call_asr_udp(a->proc, a5, a->stream, event, a->user, icmp);
    else
        mt_drv_call_asr_tcp(a->proc, a5, a->stream, event, a->user, reason, icmp);
}

/* ---- gate callbacks (the owner runs them; see mt_gate.h) ---- */

static void rx_cb(void *ctx, const uint8_t *frame, uint16_t len) {
    MtRes *r = (MtRes *)ctx;
    mt_drv_note_work(&r->armed);                 /* a frame after an early tick: after_cb queries the deadline */
    /* MultiFinder: notice a quit application before the core writes into its receive buffers: every
     * frame, one header load per recorded owner (a load and a branch without MultiFinder; Task 12) */
    if ((r->d->n_own || r->d->depth) && !mt_entry_core_ok(&r->entry, MT_SWEEP_RX)) return;   /* dropped (TCP
                                                 * retransmits); depth: frames a quit process left (round 4) */
    mt_pb_input(r->d, frame, len);
}

/* After a gate session (and an early timer tick): the watchdog, then the timer for the deadline d read at now (now is
 * read before the deadline query: the shot is never late). The Time Manager is touched only for an earlier deadline. */
static void arm_next(MtRes *r, uint32_t now, uint32_t d) {
    mt_enet_watchdog(&r->enet, now);             /* idle: one compare */
    d = mt_enet_wd_deadline(&r->enet, d, now);
    mt_timer_arm_deadline(&r->timer, d, now, &r->shot);
}

static void tick_cb(void *ctx) {
    MtRes *r = (MtRes *)ctx;
    uint32_t now = 0, dl = 0;
    if (r->timer.in_cb) {                        /* only the Time Manager task's ticks can be early */
        now = mt_os_ms();
        dl = mt_pb_next_deadline_ms(r->d);       /* O(1) since 1.1d2 (F7) */
    }
    /* 1.1d1: run from the Time Manager task (in_cb; a tick deferred behind a held gate runs in full, as before) before
     * anything is due (the timer is re-armed only for earlier deadlines): no sweep, no tick work. 1.1d2: the timer is
     * armed here with the deadline just read, and after_cb does not query it again unless its drain ran a PB */
    if (mt_drv_tick_idle(r->timer.in_cb, dl)) {
        arm_next(r, now, dl);
        mt_drv_note_early(&r->armed);
        return;
    }
    mt_drv_note_work(&r->armed);
    mt_entry_sweep(&r->entry, 0, MT_SWEEP_TIMER);   /* MultiFinder: applications that quit (Task 12) */
    if ((r->d->n_own || r->d->depth) && !mt_entry_core_ok(&r->entry, MT_SWEEP_TIMER)) return;   /* a gone owner
                                                 * not yet forgotten: no core work (no drain either) */
    mt_entry_drain(&r->entry);
    mt_pb_tick(r->d);
}

static void after_cb(void *ctx) {
    MtRes *r = (MtRes *)ctx;
    uint32_t now;
    int ran = mt_entry_drain_ok(&r->entry, MT_SWEEP_TIMER);   /* same rule as tick_cb: no drain while a gone owner
                                                 * is still recorded (its queued PBs are not dropped yet) */
    if (!mt_drv_after_query(&r->armed, ran)) return;   /* an early tick armed the timer already (tick_cb) */
    now = mt_os_ms();
    arm_next(r, now, mt_pb_next_deadline_ms(r->d));
}

static void tm_cb(void *ctx) { mt_gate_tick(&((MtRes *)ctx)->gate); }

#ifdef MT_TUNE
/* Perf builds: link.tx goes through the transmit pump (mt_enet.h), which with the lever off does what
 * mt_enet_write does; pump_cb is the pump's own Time Manager task (never enters the core).
 * MT_TXPUMP_BOOT=1 (measurement builds only, e.g. MT_TUNE=1 MT_EXTRA_CFLAGS="... -DMT_TXPUMP_BOOT=1"
 * scripts/mem-check.sh): the lever starts on, so the memory and stack rules are checked with the pump in use. */
#ifndef MT_TXPUMP_BOOT
#define MT_TXPUMP_BOOT 0
#endif
static int pump_tx(void *ctx, const uint8_t *frame, uint16_t len) {
    MtRes *r = (MtRes *)ctx;
    return mt_enet_tx_write(&r->enet, &r->pump, frame, len);
}
static void pump_cb(void *ctx) { MtRes *r = (MtRes *)ctx; mt_enet_pump_run(&r->enet, &r->pump); }
#endif

/* ---- boot (from the INIT, once) ---- */

static long boot(void *drvr);

long mt_drv_boot(void *drvr) {
    void *z = mt_mac_zone_sys();                 /* everything the boot causes lives in the system heap */
    long r = boot(drvr);
    mt_mac_zone_restore(z);
    return r;
}

/* 1.1d3: runs only at boot: cold, so GCC builds it for size (the resident driver must not grow) */
__attribute__((cold)) static long boot(void *drvr) {
    mt_limits lim;
    mt_link link;
    mt_ifconfig cfg;
    mt_dns_route rows[MT_DNS_ROUTES];
    int nrows;
    uint8_t mode = 0, cflags = 0;
    uint32_t len, off, ea, eb;
    uint8_t *raw;
    MtRes *r;
    int16_t ref;
    int cr, e;

    /* the boot stub (mt_drv_stubs.s) has already relocated the code in place */
    if (g_res) return MT_BOOT_AGAIN;
    if (mt_mac_unit_find((const uint8_t *)"\p.ipp")) return MT_BOOT_TAKEN;   /* MacTCP is there */

    cr = mt_cfg_load(&cfg, &mode, &cflags, rows, &nrows);
    mt_limits_default(&lim);
    off = ((uint32_t)sizeof(MtRes) + 7u) & ~7u;
    len = off + mt_pb_size(&lim);
    raw = (uint8_t *)mt_mac_alloc_sys(len + 4u);
    if (!raw) return MT_BOOT_NOMEM;
    r = (MtRes *)(((uintptr_t)raw + 3u) & ~(uintptr_t)3u);   /* NewPtr is only 2-aligned (obs) */
    r->raw = raw;
    r->size = len + 4u;
    mt_enet_init(&r->enet);                      /* the one zeroing: tx[] is never cleared again */
    r->cfg_result = (int16_t)cr;
    r->mode = mode;
    r->version = MT_STATUS_VERSION;
    r->cfg_flags = cflags;
#ifdef MT_NO_DHCP
    r->variant = MT_RES_VARIANT_LITE;            /* full: stays 0 (NewPtrSysClear) */
#endif

#ifdef MT_TUNE
    link.ctx = r;
    link.tx = pump_tx;
#else
    link.ctx = &r->enet;
    link.tx = mt_enet_write;
#endif
    r->d = mt_pb_init((uint8_t *)r + off, len - off, &lim, &link, LM_TICKS);
    if (!r->d) { mt_mac_free(raw); return MT_BOOT_NOMEM; }
    mt_mac_entropy(&ea, &eb);
    mt_set_entropy(r->d->s, ea, eb);
    mt_dns_set_routes(r->d->s, rows, nrows);     /* the prefs' extra DNS rows (any mode, Lite too) */
    /* Diagnostic log (prefs flag): switched on while nothing else can enter the stack, i.e. before
     * g_res is set and the gate opens (one writer context from then on). The log is read by MoofDiag
     * at task time straight from the resident block (mt_log_read: one reader context; the gate is
     * not needed, the writer never touches log_rd). */
    if (cflags & MT_CFG_FLAG_LOG) mt_log_enable(r->d->s, 1);

    g_res = r;
    mt_gate_init(&r->gate, r, rx_cb, tick_cb, after_cb);
    mt_entry_init(&r->entry, r->d, &r->gate);
    mt_os_mac_set_gate(&r->gate);
    r->stk.flags = (uint16_t)((MT_STACK_MARK ? 1 : 0) | (MT_STACK_PAINT ? 2 : 0));
    mt_os_mac_set_stack(&r->stk);
    mt_timer_init(&r->timer, tm_cb, r);
#ifdef MT_TUNE
    mt_timer_init(&r->pump.tm, pump_cb, r);
    r->pump.on = MT_TXPUMP_BOOT;
    r->d->txpump = &r->pump.on;
#endif
#ifdef MT_TRACE
    mt_trace_set(&r->trace);                     /* perf builds: the echo-path trace records from here on */
    mt_trace_mac_start(&r->trace);               /* its stopwatch (a Time Manager task) and lap_us */
#endif

    r->view.magic = MT_VIEW_MAGIC;
    r->view.version = MT_VIEW_VERSION;
    /* mt_drv_cfg_kind (mt_drv_logic.h): MoofTCP Lite (MT_NO_DHCP) ignores the mode word, a DHCP-mode
     * prefs file runs as a manual configuration with its fields (unconfigured without an address) */
#ifndef MT_NO_DHCP
    if (mt_drv_cfg_kind(cr == MT_CFG_OK, mode, cfg.addr) == MT_DRV_CFG_DHCP) {               /* Plan 4: the fields are fallbacks, the address a hint */
        r->cfg = cfg;
        r->dhcp_hint = cfg.addr;
        r->cfg.addr = 0;
        r->view.mode = 1;
    } else
#endif
    if (mt_drv_cfg_kind(cr == MT_CFG_OK, mode, cfg.addr) == MT_DRV_CFG_MANUAL) {
        r->cfg = cfg;                            /* applied at the first open (MAC known) */
        r->view.addr = cfg.addr;
    }

    e = mt_mac_unit_install(drvr, MT_DRV_UNIT, &ref);
    if (e) {
        r->enet_err = (int16_t)e;
        mt_timer_close(&r->timer);
#ifdef MT_TUNE
        mt_timer_close(&r->pump.tm);
#endif
#ifdef MT_TRACE
        mt_trace_set(0);
        mt_timer_close(&r->trace.clk);
#endif
        mt_os_mac_set_gate(0);
        mt_os_mac_set_stack(0);
        g_res = 0;
        mt_mac_free(raw);
        return MT_BOOT_NOUNIT;
    }
    r->refnum = ref;
    mt_mac_dce_storage(ref, &r->view);           /* the panel finds the view from the unit table */
#ifndef MT_NO_DHCP
    if (r->view.mode) return MT_BOOT_DHCP;
#endif
    return r->cfg.addr ? MT_BOOT_OK : MT_BOOT_UNCONFIGURED;
}

/* The first successful open brings the link up: .ENET0 cannot be opened at INIT time (obs, Task 10:
 * the DaynaPORT driver's poll reads through CurStackBase, which is -1 until the first application
 * runs: address error at its offset 0x19F8). MacTCP also opens its LAP at driver open. */
/* 1.1d3: runs only at the first OpenDriver: cold, so GCC builds it for size (the resident driver must not grow) */
__attribute__((cold)) static int16_t link_up(MtRes *r) {
    void *z;
    int e;
    if (r->enet.opened) return 0;
    z = mt_mac_zone_sys();                       /* the Ethernet driver allocates in the current zone */
    e = mt_enet_open(&r->enet, &r->gate);
    mt_mac_zone_restore(z);
    r->enet_err = (int16_t)e;
    if (e) return ipBadLapErr;
    r->mp_tune = mt_enet_mp_tune(r->enet.refnum);   /* 1.1d4: a MoofPort driver gets steadyack; any other driver,
                                                  * version or error: nothing changes, the open goes on (mt_enet_mp.h) */
    memcpy(r->cfg.mac, r->enet.mac, 6);
#ifndef MT_NO_DHCP
    if (r->view.mode)                            /* DHCP: the client starts; its DISCOVER leaves at the first tick */
        (void)mt_pb_dhcp_start(r->d, &r->cfg, r->dhcp_hint, &r->view);
    else
#endif
        mt_pb_set_config(r->d, &r->cfg);         /* gate enter/leave: after_cb arms the timer */
    r->view.linked = 1;                          /* (1.1d1: no second arm here; it would keep the same shot) */
    return 0;
}

/* Ethernet KillIO and reattach after a write stayed stuck (mt_enet_wd.c). The watchdog runs in the
 * gate, possibly at interrupt time, and only sets kill_req / reattach_req: .ENET0 may not be
 * re-entered from there (KillIO is an immediate call straight into its Control) and the
 * detach/attach need task time. They run here, from the first Control entry at task time with the
 * gate free; never in the goodbye call. The gate is owned meanwhile so rx and ticks wait in the
 * ring and link.tx is not called while the handlers are detached. */
static void enet_service(MtRes *r, const MtAnyPb *pb) {
    void *z;
    if (pb->hdr.csCode == -1 || sr_irq() || mt_os_gate_depth() != 0) return;
    z = mt_mac_zone_sys();
    MT_GATE_ENTER(&r->gate);
#ifdef MT_TUNE
    mt_enet_pump_hold(&r->pump, 1);              /* no pumped EWrite between the blocked check and the sync calls */
#endif
    mt_enet_service(&r->enet, mt_os_ms());
#ifdef MT_TUNE
    mt_enet_pump_hold(&r->pump, 0);              /* frames still queued are primed again */
#endif
    MT_GATE_LEAVE(&r->gate);                     /* after_cb re-arms the timer */
    mt_mac_zone_restore(z);
}

/* ---- Device Manager entries (from mt_drv_stubs.s: A0 = PB, A1 = DCE) ---- */

#ifndef MT_NO_DHCP
/* DHCP mode: wait for the lease, at most MT_DRV_DHCP_WAIT_TICKS (task time, interrupts on: the
 * Time Manager task and the protocol handler run the client meanwhile; DHCP-DESIGN.md section 4).
 * Never at interrupt time or with interrupts masked: answer at once there. */
static int16_t dhcp_wait(MtRes *r) {
    volatile uint8_t *conf = &r->d->configured;
    uint32_t t0 = LM_TICKS;
    if (!sr_irq())
        while (!*conf && (uint32_t)(LM_TICKS - t0) < MT_DRV_DHCP_WAIT_TICKS) {}
    return *conf ? 0 : ipBadAddr;
}
#endif

/* 1.1d3: runs only at OpenDriver: cold, so GCC builds it for size (the resident driver must not grow) */
__attribute__((cold)) int16_t mt_drv_open(void *pb, void *dce) {
    (void)pb; (void)dce;
    if (!g_res) return ipBadAddr;
#ifndef MT_NO_DHCP
    if (g_res->view.mode) {                      /* DHCP: link up, client running, wait for the lease;
                                                  * not bound in time: -23004 as unconfigured (ruling) */
        int16_t e = link_up(g_res);
        return e ? e : dhcp_wait(g_res);
    }
#endif
    /* matrix "Unconfigured run": with no address the open fails with ipBadAddr and the driver
     * stays closed (every call then gets the Device Manager's -28) */
    if (!g_res->cfg.addr) return ipBadAddr;
    return link_up(g_res);
}

int16_t mt_drv_close(void *pb, void *dce) {
    (void)pb; (void)dce;
    return -24;                                  /* closeErr: matrix 999, the driver stays open */
}

int16_t mt_drv_prime(void *pb, void *dce) {
    (void)pb; (void)dce;
    return -36;                                  /* ioErr: .IPP has no read/write */
}

int16_t mt_drv_status(void *vpb, void *dce) {
    (void)dce;
    return mt_drv_status_res(vpb, ((MtAnyPb *)vpb)->hdr.csCode, g_res);        /* private: diagnostics (MoofDiag); every other csCode -18 */
}

int16_t mt_drv_control(void *vpb, void *dce) {
    MtAnyPb *pb = (MtAnyPb *)vpb;
    MtRes *r = g_res;
    void *extra[MT_DRV_PENDQ];
    int n = 0, i;
    int16_t res;

    /* contract 1: several PBs pending at once. Every queued call is taken off, whatever its
     * csCode (a PBControl with csCode 1 left queued kept drvrActive set and hung every later call:
     * ApiProbe sweep 120.1, Task 10); an immediate call (KillIO) was never queued. PBs the Device
     * Manager queued behind ours while drvrActive was set are taken off as well and run after
     * ours, as calls made at interrupt time (they can only have come from there). */
    if (!(mt_entry_trap(pb) & MT_DRV_TRAP_IMMED))
        n = mt_mac_dequeue(pb, dce, extra, (int)MT_DRV_PENDQ);
    if (!r) { pb->hdr.ioResult = MT_PB_NOTOPEN; return MT_PB_NOTOPEN; }
    if ((r->enet.kill_req | r->enet.reattach_req) && !(mt_entry_trap(pb) & MT_DRV_TRAP_IMMED))
        enet_service(r, pb);                      /* the watchdog asked; task time only */
    if (pb->hdr.csCode == MT_DRV_ACCRUN && !sr_irq()) {   /* 1.1d2 heartbeat (SystemTask): no sweep, no owner */
        res = mt_entry_accrun(&r->entry, &r->n_accrun);
        pb->hdr.ioResult = res;
    } else {
        res = mt_entry_control(&r->entry, pb, mt_entry_trap(pb), sr_irq());
    }
    for (i = 0; i < n; i++) {
        MtAnyPb *x = (MtAnyPb *)extra[i];
        r->entry.n_adopted++;
        (void)mt_entry_control(&r->entry, x, mt_entry_trap(x), 1);
    }
    return res;
}
