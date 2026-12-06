#ifndef MT_INT_H
#define MT_INT_H

#include <stddef.h>
#include "mt.h"
#include "mt_util.h"

/*
 * Internal definitions shared by the core C files.
 *
 * ADDING A MODULE (TCP, UDP, DNS, reassembly, log, ...):
 *  1. Arena: add its size to mt_layout_calc() in mt_stack.c (one line: offset
 *     = running total, then total = mt_arena_up(total + bytes), so the NEXT section
 *     starts MT_ARENA_ALIGN-aligned) and its pointer
 *     assignment to mt_stack_init(). mt_stack_size() and mt_stack_init() both
 *     use mt_layout_calc(), so the size accounting stays authoritative.
 *  2. Timers: implement `uint32_t mt_<mod>_deadline(const mt_stack*, uint32_t now)`
 *     returning ms from now (0 = overdue) or MT_NO_DEADLINE, and
 *     `void mt_<mod>_timers(mt_stack*, uint32_t now)`. Add ONE line to mt_tick() and one to
 *     mt_next_deadline_scan() in mt_stack.c (`d = mt_dl_min(d, mt_<mod>_deadline(s, now));`).
 *     Then (1.1d2, the cached deadline below) either add the same line to mt_next_deadline() when
 *     the deadline is O(1) (a flag, one field), or, for a table, to dl_rescan() and call
 *     mt_dl_add / mt_dl_stale wherever one of its deadlines is armed, moved or removed.
 *     Plain calls, no registration table.
 *  3. If the module started life as a stub in core/mt_stubs.c, delete the stub.
 */

#define MT_ALIGN4(x) (((x) + 3u) & ~3u)
/* Internal consistency check: active in test builds only (no code in production / 68k builds). */
#ifdef MT_TEST_HOOKS
#include <assert.h>
#define MT_ASSERT(x) assert(x)
#else
#define MT_ASSERT(x) ((void)0)
#endif
/* Arena base and every section start are aligned to this: 8 where pointers are 64-bit (host
 * tests), 4 otherwise (68k). */
#define MT_ARENA_ALIGN ((uint32_t)(sizeof(void *) > 4 ? 8u : 4u))
#define MT_ETH_HDR 14u
#define MT_TXBUF_SIZE 1514u
#define MT_ETH_BCAST_IP 0xFFFFFFFFu

/* Smaller of two relative deadlines (MT_NO_DEADLINE is the maximum value). */
static inline uint32_t mt_dl_min(uint32_t a, uint32_t b) { return a < b ? a : b; }

/* 1.1d2 F7, the cached deadline. mt_stack.dl_at caches the earliest deadline of the modules with tables to scan
 * (ARP entries, TCP timers incl. ULP and the stall retry, DNS queries) while dl_state is MT_DL_AT (an overdue one
 * may be held as the time of the rescan that found it: the answer is 0 either way); MT_DL_NONE: they have none;
 * MT_DL_STALE: unknown, mt_next_deadline rescans once (dl_rescan) before it answers. Every change to one of those
 * deadlines keeps it exact:
 *  - mt_dl_add(s, at): a deadline at `at` (in the future) was armed: an earlier one replaces dl_at;
 *  - mt_dl_stale(s): one was disarmed or moved, or a table changed (the earliest may have gone).
 * A disarm is usually the earliest one anyway (the RTO cleared by an ACK), so nothing finer is kept. mt_tick marks
 * the cache stale when it ends (its timers may move anything). Test builds compare every answer with the full scan
 * (mt_next_deadline_scan). */
enum { MT_DL_STALE = 0, MT_DL_AT = 1, MT_DL_NONE = 2 };
static inline void mt_dl_stale(mt_stack *s);
void mt_dl_add(mt_stack *s, uint32_t at);       /* mt_stack.c (out of line: one copy, small code) */

/* ---- ARP ---- */
enum { MT_ARP_FREE = 0, MT_ARP_PENDING = 1, MT_ARP_RESOLVED = 2 };
/* 20 bytes. t_stamp = time of first request (pending) or of resolution. */
typedef struct {
    mt_ip4 ip;
    uint32_t t_used;
    uint32_t t_stamp;
    uint8_t mac[6];
    uint8_t state;
    uint8_t tries;       /* retry slots used while pending (a late tick skips missed slots) */
} mt_arp_entry;

/* Single frame held while its next hop resolves (len == 0: empty). Only small
 * frames wait on ARP (SYN, DNS query, ICMP echo, first UDP datagram); larger
 * ones are dropped and recovered by upper-layer retransmission. */
#define MT_PEND_MAX 256u   /* frame bytes including the 14-byte Ethernet header */
typedef struct {
    mt_ip4 nexthop;
    uint16_t len;
    uint8_t frame[MT_PEND_MAX];
} mt_pending;

/* ---- IPv4 reassembly: one slot, payload buffer in the arena ---- */
#define MT_REASM_MAX 4096u
#define MT_REASM_UNITS (MT_REASM_MAX / 8u)       /* 512 bits of 8-byte units */
#define MT_REASM_TIMEOUT_MS 15000u
typedef struct {
    uint32_t bitmap[MT_REASM_UNITS / 32u];
    uint32_t t_start;
    mt_ip4 src;
    uint16_t id;
    uint16_t got;        /* units received */
    uint16_t total;      /* payload length once the last fragment is seen, else 0 */
    uint16_t maxend;     /* highest byte offset covered so far */
    uint8_t proto;
    uint8_t active;
    uint8_t buf[MT_REASM_MAX];
} mt_reasm;

/* ---- Loopback: datagrams to our own address (cfg.addr or 127.0.0.0/8) ----
 * mt_ip_output* never puts them on the wire: each IPv4 datagram (or fragment) is copied into a
 * FIFO of MT_LO_SLOTS slots and fed to the IPv4 input path by mt_tick (mt_ip_lo_drain), never from
 * inside the output call (mt_input / mt_tick must not be re-entered). While a slot is queued
 * mt_next_deadline is 0. A drain delivers only the frames queued when it started, so every hop of
 * a self connection costs one tick and a reply generated by a delivered frame waits for the next
 * drain (bounded work per tick; no ping-pong inside one call). The slot being delivered stays
 * reserved until its dispatch returns, so a reply always lands in another slot. A full FIFO is a
 * refusal exactly like a refused link.tx (s->tx_refused, ip_lo_drops): TCP stalls and retries.
 * MT_LO_MTU is the loopback interface MTU (the frame never leaves the machine): 576, the datagram
 * size every IPv4 host must accept (RFC 791 / RFC 1122 EMTU_R); a self connection uses MSS 536,
 * larger datagrams are fragmented into the FIFO, all fragments or none: more than MT_LO_SLOTS
 * fragments (an IP payload over 1656 bytes) is MT_ERR_INVAL, more than the free slots is one
 * refusal (ip_lo_drops counts datagrams refused, not fragments). */
#define MT_LO_MTU   576u
#define MT_LO_SLOTS 3u
typedef struct {
    uint16_t len;
    uint8_t d[MT_LO_MTU];        /* the IPv4 datagram, header included (no Ethernet header) */
} mt_lo_slot;
typedef struct {
    uint8_t head, n;             /* oldest slot; slots queued (incl. one being delivered) */
    uint8_t dlv;                 /* 1 while slot `head` is being delivered */
    uint8_t left;                /* frames the running drain may still deliver (flush: 0) */
    mt_lo_slot s[MT_LO_SLOTS];
} mt_lo;

#ifdef MT_TEST_HOOKS
/* Test-only spy: mt_ip_input calls it for every datagram it is about to hand to
 * a protocol handler (including reassembled ones and unknown protocols), then
 * dispatches normally. Never compiled into production builds. */
typedef void (*mt_ip_spy_fn)(void *ctx, uint8_t proto, mt_ip4 src, mt_ip4 dst,
                             const uint8_t *pl, uint16_t len);
#endif

/* ---- UDP endpoint (arena array of lim.max_udp + 1; port 0 = free slot; the last slot is
 * reserved for the DNS resolver, apps use slots 0..max_udp-1) ----
 * Receive area: records [src(4) sport(2) len(2) data] padded to even, placed contiguously
 * in the caller's buf. head/tail are byte offsets; when a record does not fit before the
 * end, `wrap` remembers where the tail run stopped and the next record starts at 0.
 * Datagrams are given back in any order (mt_udp_done_at): a given-back record keeps its place,
 * marked src = 0xFFFFFFFF, until every older record is back; the head record is never marked. */
struct mt_udp {
    mt_stack *st;
    uint8_t *buf;
    uint32_t buflen, head, tail, wrap;
    mt_udp_cb cb;
    void *user;
    uint16_t port;
    uint16_t n;          /* records in the ring (queued datagrams, including given-back ones) */
    uint16_t nret;       /* records given back out of order but still in the ring (src = UDP_RET) */
};

/* ---- TCP (mt_tcp.c lifecycle + input, mt_tcp_out.c segment output) ----
 * TCBs live in an arena array (lim.max_tcp; used == 0 is a free slot). Sequence variables follow
 * RFC 793. Fields are ordered hot first.
 * Send queue: up to MT_SENDQ_MAX caller requests (mt_tcp_send_segs), FIFO, holding the bytes from
 * snd_una on (unacked first, then unsent) in caller memory; nothing is copied until a segment is
 * built. `left` counts a request's bytes not yet acknowledged; a request with left == 0 is
 * complete and waits at the head only until its done callback is fired (same call). The cursor
 * (sq_idx, sq_off) is the position of snd_una inside the first request with left > 0 (0, 0 if
 * none). The FIN, once sent, occupies the last sequence number but no queued byte. */
typedef struct {
    const mt_seg *segs;       /* the caller's segment array (read-only) */
    mt_send_done_cb done;
    void *ud;
    uint32_t left;            /* bytes not yet acknowledged */
    uint8_t nsegs, push;
} mt_sendreq;
enum { MT_TT_RTO, MT_TT_DELACK, MT_TT_PERSIST, MT_TT_TW, MT_TT_N };   /* tmr[] slots / tmask bits */
#define MT_TF_ACKNOW   0x01u   /* an ACK is owed: mt_tcp_output sends one if nothing carries it */
#define MT_TF_FINQ     0x02u   /* app closed: send FIN after the queued data */
#define MT_TF_FINSENT  0x04u   /* FIN transmitted at least once (occupies seq snd_max-1) */
#define MT_TF_PASSIVE  0x08u   /* SYN_RCVD reached from LISTEN: RST/timeout re-listens */
#define MT_TF_EST      0x10u   /* counted in stats.tcp_conns_open */
#define MT_TF_ULPABORT 0x20u   /* ULP timeout aborts (else only fires the event) */
#define MT_TF_STALLIDLE 0x40u  /* the output pass cut short by a refusal started idle (Nagle) */
/* flags2 */
#define MT_T2_ACKHALF  0x01u   /* one full-size segment received and not yet ACKed (ack every 2nd) */
#define MT_T2_INPUT    0x02u   /* inside in_sync for this TCB (mt_input): its own post-callback output
                                * decides the ACK; rcv_freed must not send the delayed one */
#define MT_T2_STALL    0x04u   /* the last output pass ended on a refused data/FIN segment: the
                                * stack's stall timer (s->stall_at) retries it */
#define MT_T2_SNDURG   0x08u   /* snd_up is live: segments before it carry URG */
#define MT_T2_RCVURG   0x10u   /* rcv_up is live: unread urgent data may remain */
#define MT_T2_RTTING   0x20u   /* rtt_seq/rtt_t0 hold a timed (never retransmitted) segment */
#define MT_T2_RECOV    0x40u   /* in fast recovery (until ACK >= recover) */
#define MT_T2_GAP      0x80u   /* data seen beyond rcv_nxt: ACK every in-order segment until rcv_nxt >= ooo_hi */
#define MT_TH_FIN 0x01u
#define MT_TH_SYN 0x02u
#define MT_TH_RST 0x04u
#define MT_TH_PSH 0x08u
#define MT_TH_ACK 0x10u
#define MT_TH_URG 0x20u
#define MT_TCP_DELACK_MS 100u
#define MT_TCP_STALL_MS  10u   /* retry delay after the link refused a data/FIN segment */
#define MT_TCP_QUICKACK  4u    /* the first data segments of a connection are ACKed at once */
#define MT_TCP_RTO_INIT 1000u
#define MT_TCP_RTO_MAX  60000u
#define MT_TCP_RTO_MIN  1000u  /* RFC 6298 2.4; RC2 hardware: the DaynaPORT link holds frames up to ~500 ms, 200 fired spuriously */
/* Timing constants read through these macros. Release builds: exactly the #defines above (the code is
 * byte-identical). Perf builds (MT_TUNE): a small block in the stack that mt_tune_set changes at run time. */
#ifdef MT_TUNE
#define MT_RTO_MIN(s)   ((uint32_t)(s)->tune.rto_min)
#define MT_RTO_INIT(s)  ((uint32_t)(s)->tune.rto_init)
#define MT_DELACK(s)    ((uint32_t)(s)->tune.delack_ms)
#define MT_STALL(s)     ((uint32_t)(s)->tune.stall_ms)
#define MT_QUICKACK(s)  ((uint8_t)(s)->tune.quickack)
#define MT_QACK_INC(t)  do { if ((t)->st->tune.quickack != 255u) (t)->qack++; } while (0)   /* 255 = all ACKed at once */
#define MT_DELACK_ON(s) ((s)->tune.delack_ms != 0)       /* delack 0: no delay, ACK at once */
#else
#define MT_RTO_MIN(s)   MT_TCP_RTO_MIN
#define MT_RTO_INIT(s)  MT_TCP_RTO_INIT
#define MT_DELACK(s)    MT_TCP_DELACK_MS
#define MT_STALL(s)     MT_TCP_STALL_MS
#define MT_QUICKACK(s)  MT_TCP_QUICKACK
#define MT_QACK_INC(t)  ((t)->qack++)
#define MT_DELACK_ON(s) 1
#endif
/* FIN_WAIT_2 backstop: 600 s of silence from the peer (any acceptable segment refreshes it).
 * At expiry it acts like the ULP timeout: ULP_TIMEOUT event, abort only if the abort flag is set. */
#define MT_TCP_FW2_MS   600000u
struct mt_tcp {
    mt_stack *st;
    uint32_t snd_una, snd_nxt, snd_wnd, rcv_nxt;
    uint32_t snd_max;         /* highest sequence ever sent (snd_nxt is pulled back to snd_una by
                               * go-back-N recovery; ACKs are valid up to snd_max) */
    mt_ring rcvq;             /* the whole mt_tcp_create buffer */
    uint32_t snd_wl1, snd_wl2, iss, irs;
    uint32_t ooo_hi;          /* end of the highest out-of-order segment seen (valid while MT_T2_GAP) */
    uint32_t rcv_adv;         /* right edge of the window last advertised (receiver SWS) */
    uint32_t rcv_up, snd_up;  /* urgent marks: sequence number just past the urgent data */
    uint32_t tmr[MT_TT_N];    /* absolute ms deadlines, valid where the tmask bit is set */
    uint32_t rto;             /* ms, current (backed-off) retransmission timeout */
    uint32_t srtt8, rttvar4;  /* RFC 6298 state in fixed point: srtt*8, rttvar*4 (ms); srtt8 0 = unmeasured */
    uint32_t cwnd, ssthresh, ca_acc;   /* congestion window; bytes acked toward the next CA step */
    uint32_t recover;         /* snd_max when loss recovery began (NewReno) */
    uint32_t rtt_seq, rtt_t0; /* timed segment: ACK >= rtt_seq yields a sample (t0 = send time) */
    uint32_t ulp_dl;          /* absolute ULP deadline (valid while RTO or PERSIST is armed) */
    uint32_t ulp_ms;          /* ULP timeout in ms, 0 = none */
    uint32_t tnow;            /* last clock value seen (for APIs without a `now` argument) */
    mt_ip4 rip, frip;         /* peer; listen filter */
    mt_tcp_cb cb;
    void *user;
    mt_sendreq sq[MT_SENDQ_MAX];   /* send queue, FIFO (see above) */
    uint16_t sq_off;               /* cursor: byte offset of snd_una in segs[sq_idx] */
    uint8_t sq_idx, sq_n;          /* cursor segment index; requests queued (incl. completed ones) */
    uint16_t lport, rport, flport, frport;   /* connection; listen filters (0 = any) */
    uint16_t mss;
    uint16_t rcv_mss;         /* largest payload received in one segment (clamped to the local MSS) */
    uint8_t state, flags, flags2, tmask, used, dupacks;
    uint8_t gen;              /* bumped on create/release/terminate/abort: stale deferred events are dropped */
    uint8_t qack;             /* data segments received on this connection, saturating at MT_TCP_QUICKACK */
};


/* ---- DNS (mt_dns.c) ----
 * One lazily created UDP endpoint (rx buffer inside the arena), MT_DNS_SLOTS concurrent
 * queries, and a lim.dns_cache entry cache (separate arena section). The query name is kept
 * once per slot (256 bytes) so retries and response validation can rebuild it. */
#define MT_DNS_SLOTS 4u
#define MT_DNS_RXBUF 1024u
#define MT_DNS_CNAME 64u         /* cache key / canonical name capacity (63 chars + NUL) */
typedef struct {
    char name[MT_DNS_CNAME];     /* key: the name as queried (lower case) */
    char canon[MT_DNS_CNAME];    /* canonical name from the answer */
    mt_ip4 addr[MT_DNS_MAXADDR];
    uint32_t exp;                /* absolute ms expiry */
    uint32_t used;               /* ms stamp of last use (LRU) */
    uint8_t naddr;               /* 0 = free */
    uint8_t ptr;                 /* 1 = reverse (PTR) entry: addr[0] is the key, canon the name */
} mt_dns_cent;
typedef struct {
    mt_dns_result *out;          /* NULL for a reverse lookup */
    char *pbuf;                  /* mt_dns_ptr: the caller's name buffer */
    mt_dns_ptr_cb pcb;
    mt_dns_cb cb;
    void *user;
    mt_ip4 paddr;                /* mt_dns_ptr: the address asked about */
    uint16_t pcap;
    uint32_t t0;                 /* time the current question was first sent */
    uint16_t id;
    uint8_t used, qtype, tries, dom;   /* tries = retransmissions done; dom = domain appended */
    char name[MT_DNS_NAMELEN + 1];     /* as queried, no trailing dot */
} mt_dns_q;
typedef struct {
    mt_udp *udp;                 /* NULL until the first network query */
    uint32_t rnd;                /* xorshift32 state for query IDs */
    mt_dns_q q[MT_DNS_SLOTS];
    char pname[MT_DNS_NAMELEN + 1];   /* scratch name of the one reverse lookup in flight */
    mt_dns_route route[MT_DNS_ROUTES];   /* mt_dns_set_routes; domain "" = every name */
    uint8_t nroute;
    uint8_t rx[MT_DNS_RXBUF];
} mt_dns;
void mt_dns_timers(mt_stack *s, uint32_t now);
/* The resolver's endpoint lives in the reserved slot after the app endpoints. */
mt_udp *mt_udp_create_reserved(mt_stack *s, uint16_t lport, uint8_t *buf, uint32_t buflen,
                               mt_udp_cb cb, void *user);
void mt_dns_reseed(mt_stack *s, uint32_t a, uint32_t b);
uint32_t mt_dns_deadline(const mt_stack *s, uint32_t now);

/* ---- DHCP client (mt_dhcp.c; docs/dev/DHCP-DESIGN.md) ----
 * One arena section. Retransmission times are absolute ms (wrap-safe compares); lease times are
 * seconds remaining after t_base, which mt_dhcp_timers moves forward by whole seconds (every
 * wake-up is capped so now - t_base stays far below 2^31 ms). MT_DHCP_INF = infinite / never. */
#ifndef MT_NO_DHCP
#define MT_DHCP_INF 0xFFFFFFFFu
typedef struct {
    mt_dhcp_cb cb;
    void *user;
    uint32_t rnd;                /* xorshift32 state: xids, jitter */
    uint32_t xid;                /* transaction id of the exchange in progress */
    uint32_t t_round;            /* ms: start of the exchange (the secs field) */
    uint32_t t_next;             /* ms: next send (INIT .. REQUESTING, RENEWING, REBINDING) */
    uint32_t t_sent;             /* ms: last REQUEST sent (a lease starts there, RFC 2131 4.4.1) */
    uint32_t t_base;             /* ms: base of tm[] */
    uint32_t tm[3];              /* seconds after t_base: T1 renew, T2 rebind, lease end (left) */
    uint32_t lease;              /* granted lease, s (MT_DHCP_INF infinite, 0 none) */
    mt_ip4 server, offer, hint;  /* server id; offered / leased address; requested address */
    uint32_t n_tx, n_offer, n_ack, n_nak, n_bad;
    uint8_t state, tries;        /* mt_dhcp_state; sends of the current message */
} mt_dhcp;
void mt_dhcp_timers(mt_stack *s, uint32_t now);
uint32_t mt_dhcp_deadline(const mt_stack *s, uint32_t now);
void mt_dhcp_reseed(mt_stack *s, uint32_t a, uint32_t b);
/* A BOOTP message (UDP payload, checksum already verified) for port 68 while the client runs:
 * called from mt_udp_input's no-endpoint branch. */
void mt_dhcp_input(mt_stack *s, const uint8_t *b, uint16_t n, uint32_t now);
#else /* MT_NO_DHCP: MoofTCP Lite, no client (mt_dhcp.c is not built). The hooks fold away: the
       * client is never on, so the port-68 branches in ip_in / mt_udp_input / mt_ip_output_hdr
       * are dead code and the tick / deadline chain gets nothing. */
static inline void mt_dhcp_timers(mt_stack *s, uint32_t now) { (void)s; (void)now; }
static inline uint32_t mt_dhcp_deadline(const mt_stack *s, uint32_t now) { (void)s; (void)now; return MT_NO_DEADLINE; }
static inline void mt_dhcp_reseed(mt_stack *s, uint32_t a, uint32_t b) { (void)s; (void)a; (void)b; }
static inline void mt_dhcp_input(mt_stack *s, const uint8_t *b, uint16_t n, uint32_t now) {
    (void)s; (void)b; (void)n; (void)now;
}
#endif
/* The side effects of a configuration change, after s->cfg was written (mt_set_config, the DHCP
 * client): ARP flush on an address / mask / gateway change, loopback flush on an address change,
 * MSS clamp when the MTU shrank. o* are the values before the change. */
void mt_cfg_commit(mt_stack *s, mt_ip4 oaddr, mt_ip4 omask, mt_ip4 ogw, uint16_t omtu);

struct mt_stack {
    mt_ifconfig cfg;
    mt_link link;
    mt_limits lim;
    mt_stats stats;
    uint32_t seed;           /* ISN base (mt_set_entropy a) */
    uint32_t key;            /* ISN tuple-mix key (mt_set_entropy b); 0 = no mix */
    /* arena sections */
    mt_arp_entry *arp;       /* lim.arp_entries entries */
    mt_pending *pend;
    mt_reasm *reasm;
    mt_lo *lo;               /* loopback FIFO */
    mt_udp *udp;             /* lim.max_udp app endpoints + 1 reserved for DNS (last) */
    mt_tcp *tcp;             /* lim.max_tcp TCBs */
    mt_dns *dns;
    mt_dns_cent *dcache;     /* lim.dns_cache entries */
    mt_logrec *log;          /* MT_LOG_RECS records (arena section) */
#ifndef MT_NO_DHCP
    mt_dhcp *dhcp;           /* DHCP client state (arena section; not in MoofTCP Lite) */
#endif
    /* Free-running counters, modulo 65536 (a multiple of MT_LOG_RECS); record index = counter &
     * (MT_LOG_RECS - 1). volatile: the writer may be an interrupt handler and the reader main
     * code. Assumption: exactly one writer context (log_wr) and one reader context (log_rd). */
    volatile uint16_t log_wr, log_rd;
    uint8_t log_on;
    uint8_t tx_refused;      /* set by mt_eth_send when the link refused the frame; senders that care
                              * (TCP) clear it before building a frame and read it afterwards */
    uint8_t stall_on;        /* stall_at is armed: some TCB has MT_T2_STALL */
    uint8_t tcp_hi;          /* one past the highest used TCB (0: none); every TCB scan but the free-slot
                              * search stops there (1.1d1). Raised by mt_tcp_create, lowered by mt_tcp_release */
    uint32_t stall_at;       /* absolute ms of the next stall retry (one timer for all TCBs) */
    uint32_t now;            /* last clock value seen by mt_input / mt_tick / mt_dns_query */
    uint16_t tcp_eph;        /* next ephemeral TCP port candidate */
    uint16_t lis_eph;        /* next candidate for a port-0 listen (1024..2047) */
    /* The TCP segment (if any) that mt_arp_insert just released from the held slot; consulted
     * and cleared by mt_tcp_arp_resolved so it does not retransmit that same segment. */
    struct { mt_ip4 dst; uint32_t seq; uint16_t sport, dport, len; uint8_t live; } arp_rel;
    uint16_t udp_eph;        /* next ephemeral port candidate */
    uint16_t ip_id;          /* next IPv4 identification */
    uint32_t icmp_err_next;  /* earliest time (ms) the next ICMP error we originate may be sent */
    mt_echo_cb echo_cb;
    void *echo_user;
#ifdef MT_TEST_HOOKS
    mt_ip_spy_fn ip_spy;
    void *ip_spy_ctx;
    void (*icmp_err_spy)(void *ctx, uint8_t proto, mt_ip4 dst, uint16_t lport, uint16_t rport,
                         uint8_t type, uint8_t code);
    void *icmp_err_ctx;
    void (*log_put_spy)(mt_stack *s);   /* called inside mt_log_put after the time is stored,
                                         * before the rest of the record and before log_wr moves */
#endif
#ifdef MT_TUNE
    mt_tune tune;            /* run-time timing levers (perf builds only; defaults = the MT_TCP_* defines) */
#endif
    uint32_t dl_at;          /* 1.1d2 F7: the cached earliest deadline (absolute ms) while dl_state == MT_DL_AT */
#ifdef MT_TEST_HOOKS
    uint32_t dl_scans;       /* rescans done (tests: the cache answers without one) */
#endif
    /* scratch */
    uint8_t txbuf[MT_TXBUF_SIZE];   /* upper layers build at txbuf + 14 */
    uint8_t arpbuf[60];             /* ARP requests/replies, kept apart from txbuf */
    uint8_t dl_state;        /* MT_DL_STALE / AT / NONE (in the struct's tail padding) */
};

static inline void mt_dl_stale(mt_stack *s) { s->dl_state = MT_DL_STALE; }

/* mt_stack_init's last step: the tune block gets the release constants (perf builds); release: nothing. */
#ifdef MT_TUNE
static inline mt_stack *mt_tune_init(mt_stack *s) {
    s->tune.rto_min = MT_TCP_RTO_MIN;
    s->tune.rto_init = MT_TCP_RTO_INIT;
    s->tune.delack_ms = MT_TCP_DELACK_MS;
    s->tune.stall_ms = MT_TCP_STALL_MS;
    s->tune.quickack = MT_TCP_QUICKACK;
    return s;
}
#else
#define mt_tune_init(s) (s)
#endif

#ifndef MT_NO_DHCP
static inline int mt_dhcp_on(const mt_stack *s) { return s->dhcp->state != MT_DHCP_OFF; }
#else
static inline int mt_dhcp_on(const mt_stack *s) { (void)s; return 0; }    /* Lite: never */
#endif

/* ---- Diagnostic log (mt_stack.c) ----
 * mt_log() is the only call sites use: one load + branch while the log is off. */
/* Compiler-only barrier: keeps record accesses on the correct side of the log_wr accesses. */
#if defined(__GNUC__)
#define MT_BARRIER() __asm__ volatile("" ::: "memory")
#else
#define MT_BARRIER() ((void)0)
#endif
void mt_log_put(mt_stack *s, uint8_t code, uint8_t a, uint16_t b);
static inline void mt_log(mt_stack *s, uint8_t code, uint8_t a, uint16_t b) {
    if (s->log_on) mt_log_put(s, code, a, b);
}
/* A packet was refused for the reason at this source line (b = __LINE__). Use together with the
 * drop counter. In input functions that `goto drop`, MT_DROP_GOTO records the line of the
 * failing check in the local `why`. */
#define MT_LOG_DROPPED(s, layer, line) mt_log((s), MT_LOG_DROP, (layer), (uint16_t)(line))
/* Count an IPv4-layer drop (ip_in_drops) and log it with the line of this statement. */
#define MT_DROP_IP(s) do { (s)->stats.ip_in_drops++; MT_LOG_DROPPED((s), MT_LOGL_IP, __LINE__); } while (0)
#define MT_DROP_GOTO(why) do { (why) = (uint16_t)__LINE__; goto drop; } while (0)

/* Hand a finished frame to the link; counts eth_out / eth_tx_err. 0 = sent. */
int mt_eth_tx(mt_stack *s, const uint8_t *frame, uint16_t len);

/* ARP (mt_arp.c). `arp` points at the ARP payload (after the Ethernet header). */
void mt_arp_input(mt_stack *s, const uint8_t *arp, uint16_t len, uint32_t now);
/* 1 = resolved (mac_out filled), 0 = pending (request sent, at most 1/s per entry). */
int  mt_arp_resolve(mt_stack *s, mt_ip4 nexthop, uint8_t mac_out[6], uint32_t now);
void mt_arp_insert(mt_stack *s, mt_ip4 ip, const uint8_t mac[6], uint32_t now);
void mt_arp_tick(mt_stack *s, uint32_t now);
uint32_t mt_arp_deadline(const mt_stack *s, uint32_t now);

/* Send the frame whose payload is already at txbuf + 14. Returns 1 = sent,
 * 0 = held in the pending slot awaiting ARP (replacing any older held frame);
 * a frame over MT_PEND_MAX is not held (arp_drops++, ARP request still sent) and also
 * returns 0 so the caller's retransmission logic recovers it,
 * -1 = dropped (unconfigured, oversize, or link error). nexthop
 * 255.255.255.255 goes to the Ethernet broadcast address.
 * Refusal: when link.tx refuses this frame, s->tx_refused is also set (only for the frame
 * itself, never for an ARP request sent on its behalf). Any other path that cannot take the
 * frame right now (e.g. a full loopback slot) must set it the same way, so TCP stalls and
 * retries instead of counting the frame as sent. */
int mt_eth_send(mt_stack *s, mt_ip4 nexthop, uint16_t ethertype, uint16_t payload_len,
                uint32_t now);

/* ---- IPv4 (mt_ip.c) ---- */
#define MT_IP_HDR 20u
/* `ip` points at the IPv4 header (after the Ethernet header). Validates and
 * dispatches whole datagrams (reassembling fragments). Bad frames: ip_in_drops++. */
void mt_ip_input(mt_stack *s, const uint8_t *ip, uint16_t len, uint32_t now);
/* Upper layers build their payload here (txbuf + 14 + 20, at most 1480 bytes). */
static inline uint8_t *mt_ip_payload(mt_stack *s) { return s->txbuf + MT_ETH_HDR + MT_IP_HDR; }
/* Send plen bytes already placed at mt_ip_payload(). Header: TTL 64, DF clear,
 * next ID. Routes (loopback / on-link / broadcast / gateway), fragments when 20+plen > mtu
 * (MT_LO_MTU for loopback). A full loopback FIFO sets s->tx_refused like a refused link.tx.
 * MT_OK (sent, held for ARP or dropped by the link), MT_ERR_NOROUTE,
 * MT_ERR_UNCONFIGURED, MT_ERR_INVAL. */
int mt_ip_output(mt_stack *s, mt_ip4 dst, uint8_t proto, uint16_t plen, uint32_t now);
/* (mt_ip_output_hdr and the two above) While unconfigured the only datagram they send is the DHCP
 * client's: UDP to 255.255.255.255 while it runs, from 0.0.0.0 to the Ethernet broadcast address;
 * anything else is MT_ERR_UNCONFIGURED. */
/* Same, with the payload in caller memory `pl` (any size up to 65515); the only way
 * to send datagrams larger than txbuf. pl may equal mt_ip_payload(). */
int mt_ip_output_buf(mt_stack *s, mt_ip4 dst, uint8_t proto, const uint8_t *pl, uint16_t plen,
                     uint32_t now);
/* Same, with the payload being hdr[0..hlen) followed by pl[0..plen) (hlen + plen <= 65515);
 * lets UDP send big datagrams without a contiguous copy. */
int mt_ip_output_hdr(mt_stack *s, mt_ip4 dst, uint8_t proto, const uint8_t *hdr, uint16_t hlen,
                     const uint8_t *pl, uint16_t plen, uint32_t now);

/* 127.0.0.0/8 (RFC 1122 3.2.1.3 (g)): never on the wire, looped back like our own address. */
static inline int mt_ip_is_127(mt_ip4 a) { return (a >> 24) == 127u; }
/* One of our own addresses (cfg.addr or 127/8); never true while unconfigured. Datagrams to a
 * local address are looped back; datagrams FROM one are accepted only from the loopback FIFO. */
static inline int mt_ip_is_local(const mt_stack *s, mt_ip4 a) {
    return s->cfg.addr != 0 && (a == s->cfg.addr || mt_ip_is_127(a));
}
/* Source address for a datagram to dst: dst itself for 127/8 (so replies come back to the same
 * loopback address and match the connection), else cfg.addr. Pseudo-headers must use it. */
static inline mt_ip4 mt_ip_src_for(const mt_stack *s, mt_ip4 dst) {
    return mt_ip_is_127(dst) ? dst : s->cfg.addr;
}
/* Feed the frames queued in the loopback FIFO at the start of the call to IPv4 input (mt_tick). */
void mt_ip_lo_drain(mt_stack *s, uint32_t now);
/* Drop everything queued for loopback (address change); counted in ip_lo_drops. */
void mt_ip_lo_flush(mt_stack *s);
void mt_ip_timers(mt_stack *s, uint32_t now);
uint32_t mt_ip_deadline(const mt_stack *s, uint32_t now);
#ifdef MT_TEST_HOOKS
/* The core's deadline by a full scan of every table (what mt_next_deadline answered before 1.1d2): the reference the
 * cached answer is checked against. */
uint32_t mt_next_deadline_scan(const mt_stack *s, uint32_t now);
#endif

/* Protocol handlers. */
void mt_icmp_input(mt_stack *s, mt_ip4 src, mt_ip4 dst, const uint8_t *pl, uint16_t len, uint32_t now);
void mt_udp_input(mt_stack *s, mt_ip4 src, mt_ip4 dst, const uint8_t *pl, uint16_t len, uint32_t now);
void mt_tcp_input(mt_stack *s, mt_ip4 src, mt_ip4 dst, const uint8_t *pl, uint16_t len, uint32_t now);

/* ---- ICMP (mt_icmp.c) ---- */
/* Called for ICMP dest-unreachable (3), source-quench (4), time-exceeded (11) and
 * parameter-problem (12) about a datagram WE sent. dst/lport/rport come from the
 * embedded original header (dst = original destination, lport = original source port,
 * rport = original destination port). */
void mt_tcp_icmp_error(mt_stack *s, mt_ip4 dst, uint16_t lport, uint16_t rport, uint8_t type,
                       uint8_t code);
void mt_udp_icmp_error(mt_stack *s, mt_ip4 dst, uint16_t lport, uint16_t rport, uint8_t type,
                       uint8_t code);
/* Send an ICMP error (type 3, `code`) about a received datagram src->dst whose IP payload is
 * pl/len (the IP header is not available at this layer, so a 20-byte header is synthesised:
 * ID 0, TTL 1, checksum valid; peers match on addresses, protocol and the 8 payload bytes).
 * Nothing is sent unless dst is our own unicast address and src is a unicast peer, so
 * broadcast/multicast datagrams never provoke errors. UDP closed port: code 3. */
void mt_icmp_send_unreach(mt_stack *s, mt_ip4 src, mt_ip4 dst, uint8_t proto, const uint8_t *pl,
                          uint16_t len, uint8_t code, uint32_t now);

/* ---- TCP internals ---- */
/* Every TCB state change goes through here so it can be logged (state changes are not on the
 * per-segment fast path). */
static inline void mt_tcp_set_state(mt_tcp *t, uint8_t st) {
    t->state = st;
    mt_log(t->st, MT_LOG_TCP_STATE, st, t->lport);
}
void mt_tcp_timers(mt_stack *s, uint32_t now);
uint32_t mt_tcp_deadline(const mt_stack *s, uint32_t now);
/* F7: every change to a TCB's timers (tmr/tmask, ulp_dl while the ULP deadline counts: RTO or PERSIST armed and
 * ulp_ms nonzero) calls mt_dl_add / mt_dl_stale (mt_tcp.c tmr_set / tmr_clr / ulp_at, mt_tcp_out.c arm_rto ...). */
/* An ARP entry for `ip` just resolved: every connection whose next hop is `ip` and that has
 * unacked data goes back to snd_una (go-back-N, bounded by cwnd) and resends, except for the
 * segment mt_arp_insert released from the held slot a moment ago (s->arp_rel, set by
 * mt_tcp_note_released), which is on the wire already and is skipped. */
void mt_tcp_arp_resolved(mt_stack *s, mt_ip4 ip, uint32_t now);
void mt_tcp_note_released(mt_stack *s, const uint8_t *iphdr);   /* held frame about to be sent */
/* Transmit whatever the state permits: SYN / SYN-ACK, queued data within the peer window,
 * FIN, or a pending ACK. Single decision point; every sender goes through it. */
void mt_tcp_output(mt_tcp *t, uint32_t now);
/* Window to advertise now: the receive ring's free space, except that growth smaller than
 * min(mss, ring/2) over the last advertised edge is withheld (receiver SWS avoidance). With
 * `commit` the advertised edge is recorded. Never shrinks an advertised window. */
uint32_t mt_tcp_rcv_window(mt_tcp *t, int commit);
/* Build and send one segment of t: seq, flags (ACK is added/ack filled from rcv_nxt when the
 * MT_TH_ACK bit is set), n payload bytes copied (and checksummed in the same pass) from the send
 * queue, starting off bytes past snd_una. Returns nonzero if the link refused the frame (counted
 * in tcp_tx_stalls; an owed ACK then stays owed). */
int mt_tcp_xmit(mt_tcp *t, uint32_t seq, uint8_t flags, uint32_t off, uint32_t n, uint32_t now);
/* Retransmit the first unacked segment (SYN, SYN-ACK, data from the send queue, or FIN). */
void mt_tcp_rexmit(mt_tcp *t, uint32_t now);
/* Zero-window probe: one byte of the first unsent data (does not advance snd_nxt). */
void mt_tcp_probe(mt_tcp *t, uint32_t now);
/* RTO from the RFC 6298 state (srtt + 4*rttvar, clamped), INIT while nothing is measured. */
static inline uint32_t mt_tcp_rto_base(const mt_tcp *t) {
    uint32_t r;
    if (t->srtt8 == 0) return MT_RTO_INIT(t->st);
    r = (t->srtt8 >> 3) + t->rttvar4;
    return r < MT_RTO_MIN(t->st) ? MT_RTO_MIN(t->st) : r > MT_TCP_RTO_MAX ? MT_TCP_RTO_MAX : r;
}
/* Segment without a TCB (reset replies) or with explicit fields. */
void mt_tcp_send_raw(mt_stack *s, mt_ip4 rip, uint16_t lport, uint16_t rport, uint32_t seq,
                     uint32_t ack, uint8_t flags, uint32_t now);
uint16_t mt_tcp_local_mss(const mt_stack *s);
/* Local MSS toward rip: MT_LO_MTU - 40 (536) for a loopback peer, else mt_tcp_local_mss. */
uint16_t mt_tcp_local_mss_to(const mt_stack *s, mt_ip4 rip);
/* Bytes queued from snd_una on (unacked + unsent data; completed requests hold 0). */
static inline uint32_t mt_tcp_sq_total(const mt_tcp *t) {
    return t->sq_n == 0 ? 0u : t->sq_n == 1 ? t->sq[0].left : t->sq[0].left + t->sq[1].left;
}
/* Data bytes sent and not yet ACKed: snd_max - snd_una without the FIN's sequence number while
 * the FIN is outstanding (an ACKed FIN leaves 0, never -1). */
static inline uint32_t mt_tcp_data_out(const mt_tcp *t) {
    uint32_t out = t->snd_max - t->snd_una;
    return ((t->flags & MT_TF_FINSENT) && out) ? out - 1u : out;
}
static inline uint32_t mt_tcp_pseudo(mt_ip4 src, mt_ip4 dst, uint16_t len) {
    return (src >> 16) + (src & 0xFFFFu) + (dst >> 16) + (dst & 0xFFFFu) + 6u + len;
}

#endif
