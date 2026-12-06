/* cdev_logic.c - see cdev_logic.h. No libc calls beyond what the compiler may emit (the cdev is
 * built position independent; check_pcrel.sh covers memcpy/memset when they are reached). */
#include "cdev_logic.h"
#include "mt_cfg.h"

int cdl_field_cap(int field) {
    switch (field) {
    case CFE_F_IP: case CFE_F_MASK: case CFE_F_GW: case CFE_F_DNS: return 15;
    case CFE_F_DOMAIN: return 63;
    default:
        if (field >= CFE_F_RDOM(0) && field <= CFE_F_RSRV(CFE_ROWS - 1))
            return (field - CFE_F_RDOM(0)) % 2 ? 15 : 63;
        return 0;
    }
}

int cdl_insert_ok(int cur, int sel, int n, int cap) {
    if (sel > cur) sel = cur;
    if (sel < 0) sel = 0;
    return cur - sel + n <= cap;
}

int cdl_key_inserts(unsigned char c) {
    return c >= 32 && c != 127;
}

void cdl_pcat(unsigned char *ps, const char *c) {
    while (*c && ps[0] < 255) ps[++ps[0]] = (unsigned char)*c++;
}

static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

int cdl_rows_equal(const CfeFields *a, const CfeFields *b) {
    int i;
    for (i = 0; i < CFE_ROWS; i++)
        if (!streq(a->rdom[i], b->rdom[i]) || !streq(a->rsrv[i], b->rsrv[i])) return 0;
    return 1;
}

int cdl_fields_equal(const CfeFields *a, const CfeFields *b) {
    return streq(a->ip, b->ip) && streq(a->mask, b->mask) && streq(a->gw, b->gw) &&
           streq(a->dns, b->dns) && streq(a->domain, b->domain) && !a->log == !b->log &&
           !a->dhcp == !b->dhcp && cdl_rows_equal(a, b);
}

void cdl_load_saved(const uint8_t *res, uint32_t n, CfeFields *f) {
    if (cfe_decode(res, n, f) != 0) f->log = 1;         /* no usable settings yet: log on */
}

static const char *field_name(int field) {
    switch (field) {
    case CFE_F_IP: return "IP address";
    case CFE_F_MASK: return "subnet mask";
    case CFE_F_GW: return "router address";
    case CFE_F_DNS: return "DNS server address";
    case CFE_F_DOMAIN: return "local domain";
    default: return "server in More DNS";
    }
}

void cdl_problem_text(const CfeFields *f, int rc, const CfeError *e, unsigned char *ps) {
    ps[0] = 0;
    switch (rc) {
    case CFE_OK: break;
    case CFE_E_IP:
        if (!f->ip[0]) cdl_pcat(ps, "IP address required: the other fields are set.");
        else cdl_pcat(ps, "The IP address is invalid. Type four numbers 0-255, like 192.168.1.20.");
        break;
    case CFE_E_MASK: cdl_pcat(ps, "The subnet mask is invalid (for example 255.255.255.0)."); break;
    case CFE_E_GW: cdl_pcat(ps, "The router address is invalid."); break;
    case CFE_E_DNS: cdl_pcat(ps, "The DNS server address is invalid."); break;
    case CFE_E_DOMAIN:
        cdl_pcat(ps, "The local domain is invalid: letters, digits, - _ and inner dots, up to 63.");
        break;
    case CFE_E_ADDR_RESERVED:
        cdl_pcat(ps, "The ");
        cdl_pcat(ps, field_name(e ? e->field : 0));
        cdl_pcat(ps, " is a reserved address.");
        break;
    case CFE_E_HOSTBITS:
        cdl_pcat(ps, "The IP address is the network or broadcast address of its subnet.");
        break;
    case CFE_E_GW_SELF: cdl_pcat(ps, "The router address is the IP address itself."); break;
    case CFE_E_GW_OFFNET: cdl_pcat(ps, "Note: the router is not on the IP address's subnet."); break;
    case CFE_E_RDOM:
        cdl_pcat(ps, "More DNS: a domain is missing or invalid.");
        break;
    case CFE_E_RSRV:
        cdl_pcat(ps, "More DNS: a server address is missing or invalid.");
        break;
    default: cdl_pcat(ps, "The settings are invalid."); break;
    }
}

int cdl_check_key(const CfeFields *f, int rc, const CfeError *e) {
    int field, ipempty;
    if (rc == CFE_OK) return 0;
    field = e ? e->field : 0;
    ipempty = (rc == CFE_E_IP && !f->ip[0]) ? 1 : 0;
    return (rc << 5) | (field << 1) | ipempty;    /* rc < 128, field < 16 */
}

int cdl_save_action(int rc) {
    if (cfe_is_fatal(rc)) return CDL_SAVE_REFUSE;
    return rc == CFE_E_GW_OFFNET ? CDL_SAVE_ASK_WARN : CDL_SAVE_WRITE;
}

int cdl_close_action(const CfeFields *cur, const CfeFields *saved, const CfeFields *draft, int rc) {
    if (cdl_fields_equal(cur, saved)) return draft ? CDL_CLOSE_DROP_DRAFT : CDL_CLOSE_NOTHING;
    if (!cfe_is_fatal(rc)) return CDL_CLOSE_ASK;
    if (draft && cdl_fields_equal(cur, draft)) return CDL_CLOSE_NOTHING;   /* already kept */
    return CDL_CLOSE_KEEP_DRAFT;
}

/* Draft string i: 0..4 the five fields, then per row its domain and server. */
#define DRAFT_STRS (5 + 2 * CFE_ROWS)
static char *fldw(CfeFields *f, int i, int *cap) {
    switch (i) {
    case 0: *cap = (int)sizeof f->ip; return f->ip;
    case 1: *cap = (int)sizeof f->mask; return f->mask;
    case 2: *cap = (int)sizeof f->gw; return f->gw;
    case 3: *cap = (int)sizeof f->dns; return f->dns;
    case 4: *cap = (int)sizeof f->domain; return f->domain;
    default:
        i -= 5;
        if (i % 2) { *cap = (int)sizeof f->rsrv[0]; return f->rsrv[i / 2]; }
        *cap = (int)sizeof f->rdom[0]; return f->rdom[i / 2];
    }
}
static const char *fld(const CfeFields *f, int i) {
    int cap;
    return fldw((CfeFields *)f, i, &cap);
}

static int draft_str(const uint8_t *p, uint32_t n, uint32_t *off, CfeFields *f, int i) {
    int cap;
    char *d = fldw(f, i, &cap);
    uint32_t k, j;
    if (*off >= n) return -1;
    k = p[(*off)++];
    if ((int)k >= cap || *off + k > n) return -1;
    for (j = 0; j < k; j++) {
        if (!p[*off + j]) return -1;
        d[j] = (char)p[*off + j];
    }
    d[k] = 0;
    *off += k;
    return 0;
}

uint32_t cdl_draft_encode(const CfeFields *f, uint8_t *out, uint32_t cap) {
    uint32_t n = 1;
    int i;
    if (cap < 1) return 0;
    out[0] = 4;
    for (i = 0; i < DRAFT_STRS; i++) {
        const char *s = fld(f, i);
        uint32_t k = 0;
        while (k < 63 && s[k]) k++;
        if (n + 1 + k > cap) return 0;
        out[n++] = (uint8_t)k;
        while (k--) out[n++] = (uint8_t)*s++;
        if (i == 4) {                                   /* versions 2 and 3: the flags follow the five */
            if (n + 2 > cap) return 0;
            out[n++] = f->log ? 1 : 0;                  /* version 2: the log flag */
            out[n++] = CFE_HAS_DHCP && f->dhcp ? 1 : 0; /* version 3: the DHCP flag (Lite: 0) */
        }
    }
    return n;                                           /* version 4: the More DNS rows last */
}

int cdl_draft_decode(const uint8_t *p, uint32_t n, CfeFields *f, int default_log) {
    uint32_t off = 1;
    int i;
    char *z = (char *)f;
    uint32_t k;
    for (k = 0; k < sizeof *f; k++) z[k] = 0;
    if (!p || n < 1 || p[0] < 1 || p[0] > 4) return -1;
    for (i = 0; i < 5; i++)
        if (draft_str(p, n, &off, f, i)) goto bad;
    if (p[0] >= 2) {                                    /* version 2: one flag byte, 0 or 1 */
        if (off >= n || p[off] > 1) goto bad;
        f->log = p[off++];
        if (p[0] >= 3) {                                /* version 3: the DHCP byte, 0 or 1 */
            if (off >= n || p[off] > 1) goto bad;
            f->dhcp = (uint8_t)(CFE_HAS_DHCP ? p[off] : 0);   /* Lite: no DHCP box */
            off++;
        }
    } else {
        f->log = (uint8_t)(default_log ? 1 : 0);        /* version 1 drafts had no flag */
    }
    if (p[0] >= 4)                                      /* version 4: the More DNS rows */
        for (i = 5; i < DRAFT_STRS; i++)
            if (draft_str(p, n, &off, f, i)) goto bad;
    return 0;
bad:
    for (k = 0; k < sizeof *f; k++) z[k] = 0;
    return -1;
}

/* ---- the netmask slider ---- */

static int prefix_of(mt_ip4 m) {
    int n = 0;
    while (n < 32 && (m & 0x80000000u)) { m <<= 1; n++; }
    return n;
}

int cdl_mask_prefix(const CfeFields *f) {
    mt_ip4 m, ip;
    if (f->mask[0]) return cfe_parse_mask(f->mask, &m) ? prefix_of(m) : 0;
    if (f->ip[0] && cfe_parse_ip(f->ip, &ip) && ip >= 0x01000000u && ip < 0xE0000000u)
        return prefix_of(mt_cfg_class_mask(ip));
    return 0;
}

int cdl_slider_value(int prefix) {
    if (prefix < CDL_PREFIX_MIN) return CDL_PREFIX_MIN;
    if (prefix > CDL_PREFIX_MAX) return CDL_PREFIX_MAX;
    return prefix;
}

int cdl_slider_step(int value, int part) {
    switch (part) {
    case 20: value -= 1; break;                         /* left arrow */
    case 21: value += 1; break;                         /* right arrow */
    case 22: value -= 4; break;                         /* page left */
    case 23: value += 4; break;                         /* page right */
    default: break;                                     /* the thumb: already moved */
    }
    return cdl_slider_value(value);
}

void cdl_prefix_mask(int prefix, char out[16]) {
    mt_ip4 m = 0;
    if (prefix > 0 && prefix <= 32) m = 0xFFFFFFFFu << (32 - prefix);   /* prefix 32: shift 0 */
    cfe_format_ip(m, out);
}

static void pcat_num(unsigned char *ps, uint32_t v);

void cdl_prefix_label(int prefix, unsigned char *ps) {
    ps[0] = 0;
    cdl_pcat(ps, "Prefix");
    if (prefix > 0 && prefix <= 32) {
        cdl_pcat(ps, " /");
        pcat_num(ps, (uint32_t)prefix);
    }
}

void cdl_note_text(int draft, unsigned char *ps) {
    ps[0] = 0;
    cdl_pcat(ps, draft ? "Kept from last time, not saved yet." : "Changes take effect after you restart.");
}

/* "a.b.c.d" into ps (no libc: the cdev is position independent). */
static void pcat_num(unsigned char *ps, uint32_t v) {
    char t[11];
    int i = 10;
    t[10] = 0;
    do { t[--i] = (char)('0' + v % 10u); v /= 10u; } while (v && i > 0);
    cdl_pcat(ps, t + i);
}

static void pcat_ip(unsigned char *ps, uint32_t a) {
    int k;
    for (k = 3; k >= 0; k--) {
        pcat_num(ps, (a >> (8 * k)) & 0xFFu);
        if (k) cdl_pcat(ps, ".");
    }
}

void cdl_status_text(int unit, const MtStatusView *v, uint32_t now_ticks, unsigned char *ps) {
    (void)now_ticks;                                    /* unused in MoofTCP Lite */
    ps[0] = 0;
    if (unit == CDL_UNIT_NONE) { cdl_pcat(ps, "Not loaded: restart after saving."); return; }
    if (unit == CDL_UNIT_MACTCP) { cdl_pcat(ps, "MacTCP is loaded; MoofTCP is off."); return; }
    if (!v) { cdl_pcat(ps, "MoofTCP is loaded."); return; }
#ifndef MT_NO_DHCP
    if (!v->mode)
#endif
    {                                                   /* manual (MoofTCP Lite: always) */
        if (!v->addr) { cdl_pcat(ps, "MoofTCP is loaded, not configured."); return; }
        cdl_pcat(ps, v->linked ? "MoofTCP is running at " : "MoofTCP is loaded: ");
        pcat_ip(ps, v->addr);
        cdl_pcat(ps, ".");
        return;
    }
#ifndef MT_NO_DHCP
    if (!v->linked || v->state == MT_DHCP_OFF) {
        cdl_pcat(ps, "DHCP: starts with the first network app.");
        return;
    }
    if (v->state < MT_DHCP_BOUND || !v->addr) { cdl_pcat(ps, "DHCP: asking for an address..."); return; }
    cdl_pcat(ps, "DHCP: ");
    pcat_ip(ps, v->addr);
    if (v->state != MT_DHCP_BOUND) { cdl_pcat(ps, ", renewing"); return; }
    if (v->lease_s == 0xFFFFFFFFu) { cdl_pcat(ps, " (no expiry)"); return; }
    {
        uint32_t el = (now_ticks - v->t_bound) / 60u, left = v->lease_s > el ? v->lease_s - el : 0u;
        cdl_pcat(ps, " (lease ");
        if (left >= 2u * 86400u) {
            pcat_num(ps, left / 86400u);
            cdl_pcat(ps, "d");
        } else {
            if (left >= 3600u) { pcat_num(ps, left / 3600u); cdl_pcat(ps, "h"); }
            pcat_num(ps, left % 3600u / 60u);
            cdl_pcat(ps, "m");
        }
        cdl_pcat(ps, ")");
    }
#endif
}
