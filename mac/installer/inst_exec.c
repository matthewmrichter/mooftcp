/* inst_exec.c - the installer executor (Plan 3 Task 10). See inst_exec.h; the op contract is
 * inst_plan.h. Portable: every file system access goes through the InstFs table. */
#include <string.h>
#include "inst_exec.h"

#define T_CDEV INST_FCC('c', 'd', 'e', 'v')
#define T_ZTCP INST_FCC('z', 't', 'c', 'p')
#define T_MTCP INST_FCC('m', 't', 'c', 'p')
#define T_MTPP INST_FCC('m', 't', 'p', 'p')
#define T_TEXT INST_FCC('T', 'E', 'X', 'T')
#define T_VERS INST_FCC('v', 'e', 'r', 's')

#define MAN_CAP 1024            /* a manifest is at most 9 + 8 * 64 bytes; a longer file is not ours */
#define SNAP_CAP 16             /* matching entries per folder (HFS allows one per folded name) */
#define LIST_MAX 32767          /* entries listed per folder at most (bounded loop) */
#define STOP 1                  /* internal: the debug hook stopped the run (not an OSErr) */

static const struct { const char *name; uint32_t type, creator; } trio[3] = {
    { "MacTCP", T_CDEV, T_ZTCP }, { "MacTCP DNR", T_CDEV, T_MTCP }, { "MacTCP Prep", T_MTPP, T_MTCP }
};

/* ---- names ---- */

static int fold(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int ieq(const char *a, const char *b) {     /* the planner's comparison: ASCII folding only */
    while (*a && *b) {
        if (fold((unsigned char)*a) != fold((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int is_trio_file(const InstInfo *i, const char *name) {
    int t;
    if (i->is_dir) return 0;
    for (t = 0; t < 3; t++)
        if (ieq(name, trio[t].name) && i->type == trio[t].type && i->creator == trio[t].creator) return 1;
    return 0;
}

static int tmp_ours(const InstInfo *i) {
    return !i->is_dir && ((i->type == INST_TMP_TYPE && i->creator == INST_TMP_CREATOR) || (i->type == 0 && i->creator == 0));
}

static int moof_ours(const InstInfo *i) {        /* complete or incomplete MoofTCP */
    return !i->is_dir && ((i->type == T_CDEV && i->creator == T_ZTCP) ||
                          (i->type == INST_TMP_TYPE && i->creator == INST_TMP_CREATOR));
}

static int dnr_ours(const InstInfo *i) {         /* complete or incomplete "MoofTCP DNR" */
    return !i->is_dir && ((i->type == T_CDEV && i->creator == T_MTCP) ||
                          (i->type == INST_TMP_TYPE && i->creator == INST_TMP_CREATOR));
}

static void copyname(char *dst, const char *src) {
    size_t n = strlen(src);
    if (n > INST_NAME_MAX) n = INST_NAME_MAX;
    memcpy(dst, src, n);
    dst[n] = 0;
}

/* ---- resource forks: the 'vers' 1 of the MoofTCP file and of the payload ---- */

static uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static unsigned rd16(const uint8_t *p) { return ((unsigned)p[0] << 8) | (unsigned)p[1]; }

/* Reads n bytes at offset off of a resource fork: 0 = all n bytes read. */
typedef int (*RdFn)(void *c, long off, uint8_t *p, long n);

/* Offset (inside the data area) of resource (type, id) in the map at moff..moff+mlen, or -1. Reads the
 * entries one at a time (no buffer for the whole map: any map size, 12 bytes of stack). Bounds-checked. */
static long map_find(RdFn rd, void *c, long moff, long mlen, uint32_t type, int id) {
    uint8_t b[12];
    long tl, nt, i, k, nr, rl, e, r;
    if (mlen < 30 || rd(c, moff + 24, b, 2)) return -1;
    tl = (long)rd16(b);
    if (tl + 2 > mlen || rd(c, moff + tl, b, 2)) return -1;
    nt = (long)((rd16(b) + 1) & 0xFFFF);
    for (i = 0; i < nt; i++) {
        e = tl + 2 + 8 * i;
        if (e + 8 > mlen || rd(c, moff + e, b, 8)) return -1;
        if (rd32(b) != type) continue;
        nr = (long)rd16(b + 4) + 1;
        rl = tl + (long)rd16(b + 6);
        for (k = 0; k < nr; k++) {
            r = rl + 12 * k;
            if (r + 12 > mlen || rd(c, moff + r, b, 12)) return -1;
            if ((int)(int16_t)rd16(b) == id) return ((long)b[5] << 16) | ((long)b[6] << 8) | (long)b[7];
        }
    }
    return -1;
}

/* The 'vers' 1 through a reader: packed version, variant, short string; returns the packed version
 * (0 = none or damaged). Layout of a 'vers': packed (4), region (2), short Pascal string, long Pascal
 * string. Every read is checked against the resource's length (a reader failure is a short fork). */
static uint32_t vinfo_of(RdFn rd, void *c, InstVers *out) {
    static const char lite[] = "MoofTCP Lite";
    uint8_t h[16], v[8], b[16];
    long doff, moff, mlen, r, rlen, p;
    unsigned sl, ll;
    memset(out, 0, sizeof *out);
    out->variant = INST_VAR_FULL;
    if (rd(c, 0, h, 16)) return 0;
    doff = (long)rd32(h); moff = (long)rd32(h + 4); mlen = (long)rd32(h + 12);
    if (doff < 0 || moff < 0 || mlen < 30) return 0;
    r = map_find(rd, c, moff, mlen, T_VERS, 1);
    if (r < 0 || rd(c, doff + r, v, 8) || rd32(v) < 4) return 0;
    out->packed = rd32(v + 4);
    rlen = (long)rd32(v);
    p = doff + r + 4;                               /* the resource data */
    if (rlen < 7 || rd(c, p + 6, b, 1)) return out->packed;
    sl = b[0];
    if (7 + (long)sl > rlen) return out->packed;
    if (sl > 0 && rd(c, p + 7, b, (long)(sl > 15 ? 15 : sl))) return out->packed;
    memcpy(out->vstr, b, sl > 15 ? 15 : sl);
    out->vstr[sl > 15 ? 15 : sl] = 0;
    if (8 + (long)sl > rlen || rd(c, p + 7 + (long)sl, b, 1)) return out->packed;
    ll = b[0];
    if (ll >= sizeof lite - 1 && 8 + (long)sl + (long)(sizeof lite - 1) <= rlen &&
        !rd(c, p + 8 + (long)sl, b, (long)(sizeof lite - 1)) && !memcmp(b, lite, sizeof lite - 1))
        out->variant = INST_VAR_LITE;
    return out->packed;
}

typedef struct { const uint8_t *f; long len; } MemFork;
static int mem_rd(void *c, long off, uint8_t *p, long n) {
    const MemFork *m = (const MemFork *)c;
    if (off < 0 || n < 0 || off > m->len || n > m->len - off) return -1;
    memcpy(p, m->f + off, (size_t)n);
    return 0;
}

uint32_t inst_fork_vinfo(const uint8_t *f, long len, InstVers *v) {
    MemFork m;
    InstVers t;
    if (!v) v = &t;
    memset(v, 0, sizeof *v);
    if (!f || len < 16) return 0;
    m.f = f; m.len = len;
    return vinfo_of(mem_rd, &m, v);
}

uint32_t inst_fork_vers(const uint8_t *f, long len) {
    return inst_fork_vinfo(f, len, NULL);
}

/* the same, read through the table (only ever called for the MoofTCP file) */
typedef struct { const InstFs *fs; long dir; const char *name; } FsFork;
static int fs_rd(void *c, long off, uint8_t *p, long n) {
    const FsFork *f = (const FsFork *)c;
    long got = 0;
    if (off < 0 || n < 0) return -1;
    if (f->fs->read(f->fs->ctx, f->dir, f->name, 1, off, p, n, &got) || got != n) return -1;
    return 0;
}
static uint32_t file_vinfo(const InstFs *fs, long dir, const char *name, InstVers *v) {
    FsFork f;
    f.fs = fs; f.dir = dir; f.name = name;
    return vinfo_of(fs_rd, &f, v);
}

/* ---- the snapshot ---- */

static const char *const sys_names[] = { "MacTCP", "MacTCP DNR", "MacTCP Prep", INST_MOOF_NAME, INST_MOOF_TMP,
                                         INST_PREFS_NAME, INST_DISABLED, NULL };
static const char *const dis_names[] = { "MacTCP", "MacTCP DNR", "MacTCP Prep", INST_MANIFEST_NAME,
                                         INST_MANIFEST_TMP, NULL };
static const char *const trio_names[] = { "MacTCP", "MacTCP DNR", "MacTCP Prep", NULL };
/* Control Panels: the MacTCP set, and our own two files, which work only in the System Folder itself (System 7's
 * Finder puts a control panel dropped on the System Folder icon into Control Panels). */
static const char *const cp_names[] = { "MacTCP", "MacTCP DNR", "MacTCP Prep", INST_MOOF_NAME, INST_DNR_NAME, NULL };

/* The directory ID of a manifest or path folder other than the System Folder and the Disabled folder;
 * 0 = unknown, or this system has none. */
static long place_dir(const InstFs *fs, const char *folder) {
    return ieq(folder, INST_CPANELS) ? fs->cpdir : ieq(folder, INST_PREFSDIR) ? fs->prefdir : 0;
}

static int listed(const char *const *names, const char *n) {
    int i;
    for (i = 0; names[i]; i++) if (ieq(names[i], n)) return 1;
    return 0;
}

/* Lists a folder into e[] (room for cap entries) keeping only what the planner can look at: the names in `names`, and
 * (keep_other) the first other entry, so the planner still sees "the folder is not empty". Every
 * other entry is irrelevant to it (it matches entries by these names only, and for the Disabled
 * folder counts the rest only against zero). Returns the count or an OSErr / INST_OS_IO on overflow. */
static int snap_dir(const InstFs *fs, long dir, const char *const *names, int keep_other, InstEntry *e, int cap) {
    InstEntry t;
    int i, n = 0, other = 0, rc;
    for (i = 1; i <= LIST_MAX; i++) {
        memset(&t, 0, sizeof t);
        rc = fs->list(fs->ctx, dir, i, &t);
        if (rc == INST_OS_FNF) return n;
        if (rc) return rc;
        t.name[31] = 0;
        if (!t.name[0]) continue;
        t.vers = 0;
        if (listed(names, t.name)) {
            if (n >= cap) return INST_OS_IO;
            e[n++] = t;
        } else if (keep_other && !other) {
            if (n >= cap) return INST_OS_IO;
            e[n++] = t; other = 1;
        }
    }
    return INST_OS_IO;
}

typedef struct {
    InstEntry sys[SNAP_CAP], dis[SNAP_CAP];
    int nsys, ndis;
    long disdir;
    InstManifest man;
    int man_ok;               /* 1 = a manifest (X, else X.tmp) decoded into man */
    char misplaced[32];       /* "MoofTCP" or "MoofTCP DNR" found in Control Panels (any type), else "" */
} Snap;

static int read_manifest(const InstFs *fs, long dir, const char *name, InstManifest *m) {
    static uint8_t buf[MAN_CAP + 1];            /* one run at a time: static is fine, keeps the stack small */
    InstInfo i;
    long got;
    if (fs->info(fs->ctx, dir, name, &i) || i.is_dir) return 0;
    if (fs->read(fs->ctx, dir, name, 0, 0, buf, MAN_CAP + 1, &got) || got < 0 || got > MAN_CAP) return 0;
    return inst_manifest_decode((const char *)buf, (size_t)got, m) >= 0;
}

/* adds the MacTCP files of a System 7 folder to the System Folder's entries; in Control Panels, notes our
 * own files instead of adding them (the planner must never take one for the System Folder's) */
static int snap_place(const InstFs *fs, long dir, int where, Snap *s) {
    static InstEntry e[SNAP_CAP];              /* one run at a time, as read_manifest's buffer */
    int rc, i;
    if (dir == 0 || dir == fs->sysdir) return 0;
    rc = snap_dir(fs, dir, where == INST_IN_CPANELS ? cp_names : trio_names, 0, e, SNAP_CAP);
    if (rc < 0) return rc;
    for (i = 0; i < rc; i++) {
        if (!listed(trio_names, e[i].name)) {
            if (!s->misplaced[0]) copyname(s->misplaced, e[i].name);
            continue;
        }
        if (s->nsys >= SNAP_CAP) return INST_OS_IO;
        s->sys[s->nsys] = e[i];
        s->sys[s->nsys++].where = (uint8_t)where;
    }
    return 0;
}

/* MoofTCP or "MoofTCP DNR" in Control Panels: Install and Remove both stop (0 ops) and say where it is. A
 * MoofTCP there still loads (System 7 runs every control panel's INIT), so Remove must not say it is gone,
 * nor Install add a second one. */
static int misplaced(const Snap *s, InstResult *r) {
    if (!s->misplaced[0]) return 0;
    strcpy(r->blocker, s->misplaced);
    r->msg = INST_BLOCKED_CPANELS;
    return 1;
}

static int take_snapshot(const InstFs *fs, Snap *s, InstResult *res) {
    InstInfo di;
    int i, rc;
    res->sys7 = fs->cpdir != 0;
    memset(s, 0, sizeof *s);
    rc = snap_dir(fs, fs->sysdir, sys_names, 0, s->sys, SNAP_CAP);
    if (rc < 0) { res->oserr = rc; return -1; }
    s->nsys = rc;
    rc = snap_place(fs, fs->cpdir, INST_IN_CPANELS, s);
    if (!rc) rc = snap_place(fs, fs->prefdir, INST_IN_PREFS, s);
    if (rc) { res->oserr = rc; return -1; }
    s->ndis = -1;
    for (i = 0; i < s->nsys; i++) {
        InstEntry *e = &s->sys[i];
        if (ieq(e->name, INST_PREFS_NAME) && !e->is_dir) res->prefs = 1;
        if (ieq(e->name, INST_MOOF_NAME) && !e->is_dir && e->type == T_CDEV && e->creator == T_ZTCP) {
            InstVers v;
            e->vers = file_vinfo(fs, fs->sysdir, e->name, &v);
            e->variant = (uint8_t)v.variant;
            res->had = 1; res->old_vers = v.packed; res->old_variant = v.variant;
            memcpy(res->old_vstr, v.vstr, sizeof res->old_vstr);
        } else if (!e->is_dir && ((ieq(e->name, INST_MOOF_NAME) && e->type == INST_TMP_TYPE && e->creator == INST_TMP_CREATOR) ||
                                  ieq(e->name, INST_MOOF_TMP)) && !res->had) {
            res->had = 2;                           /* an interrupted write */
        }
        if (ieq(e->name, INST_DISABLED) && e->is_dir) {
            rc = fs->info(fs->ctx, fs->sysdir, e->name, &di);
            if (rc) { res->oserr = rc; return -1; }
            if (!di.is_dir) { res->oserr = INST_OS_IO; return -1; }
            s->disdir = di.dirid;
            rc = snap_dir(fs, di.dirid, dis_names, 1, s->dis, SNAP_CAP);
            if (rc < 0) { res->oserr = rc; return -1; }
            s->ndis = rc;
        }
    }
    if (s->ndis >= 0) {
        for (i = 0; i < s->ndis; i++)               /* a manifest without MoofTCP: an interrupted install or remove */
            if (!res->had && (ieq(s->dis[i].name, INST_MANIFEST_NAME) || ieq(s->dis[i].name, INST_MANIFEST_TMP)))
                res->had = 2;
        s->man_ok = read_manifest(fs, s->disdir, INST_MANIFEST_NAME, &s->man);
        if (!s->man_ok) s->man_ok = read_manifest(fs, s->disdir, INST_MANIFEST_TMP, &s->man);
        if (!s->man_ok) memset(&s->man, 0, sizeof s->man);
        for (i = 0; i < s->man.n; i++)              /* parked under System 7, now running System 6 */
            if ((ieq(s->man.e[i].folder, INST_CPANELS) || ieq(s->man.e[i].folder, INST_PREFSDIR)) &&
                !place_dir(fs, s->man.e[i].folder)) strcpy(s->man.e[i].folder, INST_SYSFOLDER);
    }
    return 0;
}

/* ---- running ops ---- */

/* the debug hook: 1 = stop now (do not make this change) */
static int mut(InstCtx *x) {
    if (x->stop_after > 0 && x->mutations >= x->stop_after) return STOP;
    x->mutations++;
    return 0;
}

/* Every change is flushed at once, so what is on the disk after a power loss is exactly a prefix of
 * the changes (the crash model of inst_plan.h). Observed in Snow before this: a kill after a debug stop
 * lost the unflushed catalog changes of the op in progress (recoverable, but not the state named). */
static int done_call(InstCtx *x, int rc) {
    if (rc == 0) {
        x->committed++;
        rc = x->fs->flush(x->fs->ctx);
    }
    return rc;
}

#define MUT(call) (mut(x) ? STOP : done_call(x, (call)))

/* ":System Folder:a" -> (sysdir, a); ":System Folder:MacTCP (Disabled):a" -> (Disabled's ID, a); the
 * same with Control Panels and Preferences */
static int resolve(InstCtx *x, const char *path, long *dir, char *name) {
    const InstFs *fs = x->fs;
    char c[3][32];
    int n = 0;
    size_t l;
    const char *p = path, *q;
    InstInfo i;
    if (*p != ':') return INST_X_PATH;
    p++;
    while (*p) {
        if (n >= 3) return INST_X_PATH;
        q = strchr(p, ':');
        l = q ? (size_t)(q - p) : strlen(p);
        if (l == 0 || l > INST_NAME_MAX) return INST_X_PATH;
        memcpy(c[n], p, l); c[n][l] = 0; n++;
        p += l;
        if (*p == ':') p++;
    }
    if (n < 2 || strcmp(c[0], INST_SYSFOLDER)) return INST_X_PATH;
    if (n == 2) {
        *dir = fs->sysdir;
    } else if ((*dir = place_dir(fs, c[1])) == 0) {
        if (!ieq(c[1], INST_DISABLED)) return INST_X_PATH;
        if (fs->info(fs->ctx, fs->sysdir, c[1], &i) || !i.is_dir) return INST_X_CHANGED;
        *dir = i.dirid;
    }
    strcpy(name, c[n - 1]);
    return 0;
}

/* 0, STOP, an OSErr, CHANGED (the target exists or not, or has a type, other than the snapshot said) or
 * REFUSED (the op names an object this installer may never change) */
#define CHANGED (-1000 - INST_X_CHANGED)
#define REFUSED (-1000 - INST_X_REFUSED)

static int exists(const InstFs *fs, long dir, const char *name, InstInfo *i) {
    int rc = fs->info(fs->ctx, dir, name, i);
    if (rc == INST_OS_FNF) return 0;
    if (rc) return rc;
    return 1;
}

/* ---- the safe-target check: EVERY change goes through it, right before its file system call ----
 * A role names what the object must be. Folder and name are checked first (REFUSED: never touched,
 * whatever a planner bug or a hostile op list says), then existence and type against the role
 * (CHANGED: a stale snapshot). So the executor can change only these objects:
 *   R_MOOF      ":System Folder:MoofTCP"                   cdev/ztcp, or our incomplete MTMP/mtin
 *   R_MOOF_TMP  ":System Folder:MoofTCP.tmp"               our temp types (MTMP/mtin or zero-info)
 *   R_DNR       ":System Folder:MoofTCP DNR"               cdev/mtcp, or our incomplete MTMP/mtin
 *   R_MAN       ":System Folder:MacTCP (Disabled):MoofTCP Manifest"   a file
 *   R_MAN_TMP   ":System Folder:MacTCP (Disabled):MoofTCP Manifest.tmp"   our temp types
 *   R_TRIO      a MacTCP set file (name AND its type/creator) in the System Folder, the Disabled folder,
 *               or System 7's Control Panels or Preferences:
 *               only ever catalog-moved (g_move), never deleted, renamed, retyped or opened
 *   R_DIS       ":System Folder:MacTCP (Disabled)"         a folder (mkdir / rmdir only) */
enum { R_MOOF, R_MOOF_TMP, R_DNR, R_MAN, R_MAN_TMP, R_TRIO, R_DIS };
enum { M_ANY, M_EXISTS, M_ABSENT };

static int is_trio_name(const char *n) {
    int k;
    for (k = 0; k < 3; k++) if (ieq(n, trio[k].name)) return 1;
    return 0;
}

static int guard(InstCtx *x, int role, long dir, const char *name, int must) {
    const InstFs *fs = x->fs;
    InstInfo i, d;
    long disdir = -1;
    int ex, ok;
    if (fs->info(fs->ctx, fs->sysdir, INST_DISABLED, &d) == 0 && d.is_dir) disdir = d.dirid;
    switch (role) {
    case R_MOOF:     ok = dir == fs->sysdir && ieq(name, INST_MOOF_NAME); break;
    case R_MOOF_TMP: ok = dir == fs->sysdir && ieq(name, INST_MOOF_TMP); break;
    case R_DNR:      ok = dir == fs->sysdir && ieq(name, INST_DNR_NAME); break;
    case R_MAN:      ok = disdir >= 0 && dir == disdir && ieq(name, INST_MANIFEST_NAME); break;
    case R_MAN_TMP:  ok = disdir >= 0 && dir == disdir && ieq(name, INST_MANIFEST_TMP); break;
    case R_TRIO:     ok = is_trio_name(name) && dir != 0 && (dir == fs->sysdir || (disdir >= 0 && dir == disdir) ||
                                                   dir == fs->cpdir || dir == fs->prefdir); break;
    case R_DIS:      ok = dir == fs->sysdir && ieq(name, INST_DISABLED); break;
    default:         ok = 0; break;
    }
    if (!ok) return REFUSED;
    ex = exists(fs, dir, name, &i);
    if (ex < 0) return ex;
    if ((must == M_EXISTS && !ex) || (must == M_ABSENT && ex)) return CHANGED;
    if (!ex) return 0;
    switch (role) {
    case R_MOOF:     ok = moof_ours(&i); break;
    case R_DNR:      ok = dnr_ours(&i); break;
    case R_MOOF_TMP:
    case R_MAN_TMP:  ok = tmp_ours(&i); break;
    case R_MAN:      ok = !i.is_dir; break;
    case R_TRIO:     ok = is_trio_file(&i, name); break;
    default:         ok = i.is_dir; break;          /* R_DIS */
    }
    return ok ? 0 : CHANGED;
}

/* the guarded changes: check, then (debug hook) the call */
static int g_del(InstCtx *x, int role, long dir, const char *name) {
    int rc = guard(x, role, dir, name, M_EXISTS);
    return rc ? rc : MUT(x->fs->del(x->fs->ctx, dir, name));
}
static int g_create(InstCtx *x, int role, long dir, const char *name) {
    int rc = guard(x, role, dir, name, M_ABSENT);
    return rc ? rc : MUT(x->fs->create(x->fs->ctx, dir, name));
}
static int g_setinfo(InstCtx *x, int role, long dir, const char *name, uint32_t t, uint32_t c, uint16_t fl) {
    int rc = guard(x, role, dir, name, M_EXISTS);
    return rc ? rc : MUT(x->fs->setinfo(x->fs->ctx, dir, name, t, c, fl));
}
static int g_write(InstCtx *x, int role, long dir, const char *name, int rsrc, const uint8_t *p, long n) {
    int rc = guard(x, role, dir, name, M_EXISTS);
    return rc ? rc : MUT(x->fs->write(x->fs->ctx, dir, name, rsrc, p, n));
}
static int g_rename(InstCtx *x, int rfrom, int rto, long dir, const char *from, const char *to) {
    int rc = guard(x, rfrom, dir, from, M_EXISTS);
    if (!rc) rc = guard(x, rto, dir, to, M_ABSENT);
    return rc ? rc : MUT(x->fs->rename(x->fs->ctx, dir, from, to));
}
static int g_move(InstCtx *x, long fromdir, const char *name, long todir, const char *toname) {
    int rc;
    if (strcmp(name, toname) || fromdir == todir) return REFUSED;
    rc = guard(x, R_TRIO, fromdir, name, M_EXISTS);
    if (!rc) rc = guard(x, R_TRIO, todir, toname, M_ABSENT);
    return rc ? rc : MUT(x->fs->move(x->fs->ctx, fromdir, name, todir));
}

typedef struct {
    const uint8_t *data, *rsrc;
    long dlen, rlen;
    uint32_t type, creator;
    uint16_t flags;
    int manifest, dnr;
} WSpec;

/* The 5 steps of inst_plan.h. x->res->step tracks the step. rx/rt: the roles of X and of its temp. */
static int write_file(InstCtx *x, long dir, const char *X, const char *T, const WSpec *w) {
    const InstFs *fs = x->fs;
    InstInfo i;
    InstManifest tm;
    int rc, ex, rx = w->manifest ? R_MAN : w->dnr ? R_DNR : R_MOOF, rt = w->manifest ? R_MAN_TMP : R_MOOF_TMP;
    x->res->step = INST_W_PROMOTE;
    if (w->manifest) {                              /* 1. promote a decodable X.tmp when X is absent */
        ex = exists(fs, dir, X, &i);
        if (ex < 0) return ex;
        if (!ex && read_manifest(fs, dir, T, &tm))
            if ((rc = g_rename(x, rt, rx, dir, T, X)) != 0) return rc;
    }
    x->res->step = INST_W_TEMP;                     /* 2. a fresh, non-loadable temp */
    ex = exists(fs, dir, T, &i);
    if (ex < 0) return ex;
    if (ex && (rc = g_del(x, rt, dir, T)) != 0) return rc;
    if ((rc = g_create(x, rt, dir, T)) != 0) return rc;
    if ((rc = g_setinfo(x, rt, dir, T, INST_TMP_TYPE, INST_TMP_CREATOR, w->flags)) != 0) return rc;
    if (w->dlen > 0 || w->manifest)
        if ((rc = g_write(x, rt, dir, T, 0, w->data, w->dlen)) != 0) return rc;
    if (w->rlen > 0)
        if ((rc = g_write(x, rt, dir, T, 1, w->rsrc, w->rlen)) != 0) return rc;
    if ((rc = fs->flush(fs->ctx)) != 0) return rc;
    x->res->step = INST_W_DELETE;                   /* 3. the old X goes */
    ex = exists(fs, dir, X, &i);
    if (ex < 0) return ex;
    if (ex && (rc = g_del(x, rx, dir, X)) != 0) return rc;
    x->res->step = INST_W_RENAME;                   /* 4. */
    if ((rc = g_rename(x, rt, rx, dir, T, X)) != 0) return rc;
    x->res->step = INST_W_RETYPE;                   /* 5. only now loadable / final */
    if ((rc = g_setinfo(x, rx, dir, X, w->type, w->creator, w->flags)) != 0) return rc;
    return fs->flush(fs->ctx);
}

static int run1(InstCtx *x, const InstOp *o, const InstManifest *man, const InstPayload *pl) {
    const InstFs *fs = x->fs;
    char name[32], name2[32];
    long dir, dir2;
    WSpec w;
    int rc;
    static char mbuf[MAN_CAP];
    const char *path = (o->kind == INST_MKDIR || o->kind == INST_WRITE_MANIFEST || o->kind == INST_WRITE_MOOF ||
                        o->kind == INST_WRITE_DNR) ? o->to : o->from;

    rc = resolve(x, path, &dir, name);
    if (rc) return -1000 - rc;
    copyname(x->res->op_name, name);
    switch (o->kind) {
    case INST_MKDIR:
        rc = guard(x, R_DIS, dir, name, M_ABSENT);
        return rc ? rc : MUT(fs->mkdir(fs->ctx, dir, name));
    case INST_RMDIR:
        return g_del(x, R_DIS, dir, name);              /* PBHDelete: refuses a folder that is not empty */
    case INST_MOVE:
        rc = resolve(x, o->to, &dir2, name2);
        if (rc) return -1000 - rc;
        return g_move(x, dir, name, dir2, name2);       /* the planner only ever moves the MacTCP set */
    case INST_DELETE_MOOF:
        return g_del(x, R_MOOF, dir, name);
    case INST_DELETE_DNR:
        return g_del(x, R_DNR, dir, name);
    case INST_DELETE_MANIFEST:
        return g_del(x, R_MAN, dir, name);
    case INST_DELETE_TEMP:
        return g_del(x, ieq(name, INST_MOOF_TMP) ? R_MOOF_TMP : R_MAN_TMP, dir, name);
    case INST_WRITE_MANIFEST:
        if (!man) return -1000 - INST_X_PATH;
        rc = guard(x, R_MAN, dir, name, M_ANY);       /* the name and folder before anything else */
        if (rc) return rc;
        rc = inst_manifest_encode(man, mbuf, sizeof mbuf);
        if (rc <= 0) return -1000 - INST_X_PLAN;
        memset(&w, 0, sizeof w);
        w.data = (const uint8_t *)mbuf; w.dlen = rc; w.type = T_TEXT; w.creator = T_ZTCP; w.manifest = 1;
        return write_file(x, dir, name, INST_MANIFEST_TMP, &w);
    case INST_WRITE_MOOF:
        if (!pl) return -1000 - INST_X_PATH;
        rc = guard(x, R_MOOF, dir, name, M_ANY);
        if (rc) return rc;
        memset(&w, 0, sizeof w);
        w.data = pl->data; w.dlen = pl->dlen; w.rsrc = pl->rsrc; w.rlen = pl->rlen;
        w.type = pl->type; w.creator = pl->creator; w.flags = pl->flags;
        return write_file(x, dir, name, INST_MOOF_TMP, &w);
    case INST_WRITE_DNR:
        if (!pl || !pl->dnr) return -1000 - INST_X_PATH;
        rc = guard(x, R_DNR, dir, name, M_ANY);
        if (rc) return rc;
        memset(&w, 0, sizeof w);
        w.rsrc = pl->dnr; w.rlen = pl->dnrlen; w.type = T_CDEV; w.creator = T_MTCP; w.dnr = 1;
        return write_file(x, dir, name, INST_MOOF_TMP, &w);
    }
    return -1000 - INST_X_PATH;
}

int inst_run(InstCtx *x, const InstOp *ops, int n, const InstManifest *man, const InstPayload *pl) {
    InstResult *r = x->res;
    int k, rc;
    r->nops = n; r->done = 0; r->op_index = -1; r->status = INST_X_OK;
    for (k = 0; k < n; k++) {
        r->step = 0; r->op_name[0] = 0;
        rc = run1(x, &ops[k], man, pl);
        if (rc == 0) rc = x->fs->flush(x->fs->ctx);
        r->mutations = x->mutations;
        r->committed = x->committed;
        if (rc == 0) { r->done = k + 1; continue; }
        r->op_index = k;
        r->op_kind = ops[k].kind;
        if (rc == STOP) r->status = INST_X_STOPPED;
        else if (rc <= -1000) r->status = -1000 - rc;
        else { r->status = INST_X_OSERR; r->oserr = rc; }
        return r->status;
    }
    return INST_X_OK;
}

static void res_init(InstResult *r, int remove) {
    memset(r, 0, sizeof *r);
    r->remove = remove;
    r->op_index = -1;
}

static int count_moves(const InstOp *ops, int n) {
    int k, m = 0;
    for (k = 0; k < n; k++) m += ops[k].kind == INST_MOVE;
    return m;
}

/* "MoofTCP DNR". A program's resolver glue (Apple's dnr.c) looks for the 'dnrp' in cdev/ztcp files and then
 * in cdev/mtcp ones. On System 7 it looks for ztcp only in Control Panels, so it misses MoofTCP in the
 * System Folder; and MoofTCP cannot live in Control Panels, because System 7.5.3 hides and retypes every
 * ztcp file there that is not called "MacTCP". It does look for mtcp in the System Folder. So there Install
 * writes the resolver once more as a small cdev/mtcp file, last; Remove deletes it first.
 * Both add their op to the plan and return the new count (0 with a BLOCKED message in r). */
static int blocked_dnr(const InstInfo *i, InstResult *r) {
    if (dnr_ours(i) && !i->locked) return 0;
    strcpy(r->blocker, INST_DNR_NAME);
    r->msg = dnr_ours(i) ? INST_BLOCKED_LOCKED : INST_BLOCKED_COLLISION;
    return 1;
}

static int plan_dnr(const InstFs *fs, int remove, InstOp *ops, int n, InstResult *r) {
    InstOp o;
    InstInfo i;
    int k, ex = exists(fs, fs->sysdir, INST_DNR_NAME, &i), write = !ex;
    if (ex < 0) { r->oserr = ex; return ex; }
    if (n == 0 && r->msg != INST_ALREADY_INSTALLED && r->msg != INST_NOTHING_TO_REMOVE) return 0;     /* blocked */
    memset(&o, 0, sizeof o);
    if (remove) {
        if (!ex || !dnr_ours(&i)) return n;                      /* a foreign file of that name stays */
        if (blocked_dnr(&i, r)) return 0;
        o.kind = INST_DELETE_DNR;
        strcpy(o.from, ":" INST_SYSFOLDER ":" INST_DNR_NAME);
        memmove(ops + 1, ops, (size_t)n * sizeof *ops);
        ops[0] = o;
        if (n == 0) r->msg = INST_REMOVED_NO_MACTCP;
        return n + 1;
    }
    if (!r->sys7) return n;
    if (ex && (i.is_dir || i.type != T_CDEV || i.creator != T_MTCP)) write = 1;      /* incomplete, or foreign: blocked */
    for (k = 0; k < n; k++) if (ops[k].kind == INST_WRITE_MOOF) write = 1;
    if (!write) return n;
    if (ex && blocked_dnr(&i, r)) return 0;
    o.kind = INST_WRITE_DNR;
    strcpy(o.to, ":" INST_SYSFOLDER ":" INST_DNR_NAME);
    ops[n] = o;
    if (n == 0) r->msg = INST_ADDED_DNR;
    return n + 1;
}

/* nothing is done on a locked volume, nor without room for a temp copy beside the old file */
static int pre_checks(const InstFs *fs, const InstOp *ops, int n, const InstPayload *pl, InstResult *r) {
    long freeb = 0, need = 0;
    int locked = 0, k, rc;
    rc = fs->volinfo(fs->ctx, &freeb, &locked);
    if (rc) { r->oserr = rc; return INST_X_SNAPSHOT; }
    if (locked) return INST_X_VOLLOCKED;
    for (k = 0; k < n; k++) {
        if (ops[k].kind == INST_WRITE_MOOF && pl) need += pl->rlen + pl->dlen + 16384L;
        if (ops[k].kind == INST_WRITE_DNR && pl) need += pl->dnrlen + 4096L;
        if (ops[k].kind == INST_WRITE_MANIFEST || ops[k].kind == INST_MKDIR) need += 4096L;
    }
    if (need > freeb) return INST_X_NOSPACE;
    return INST_X_OK;
}

int inst_do_install(const InstFs *fs, const InstPayload *pl, long stop_after, InstResult *res) {
    static Snap s;
    static InstOp ops[INST_OPS_MAX];
    InstManifest man;
    InstCtx x;
    InstVers pv;
    uint32_t v;
    int n;
    res_init(res, 0);
    v = pl ? inst_fork_vinfo(pl->rsrc, pl->rlen, &pv) : 0;
    if (!pl || !pl->rsrc || pl->rlen <= 0 || v == 0 || pl->dlen < 0 || (pl->dlen > 0 && !pl->data))
        return res->status = INST_X_PAYLOAD;
    res->variant = pv.variant;
    res->vers = v;
    if (take_snapshot(fs, &s, res) < 0) return res->status = INST_X_SNAPSHOT;
    if (res->sys7 && (!pl->dnr || pl->dnrlen <= 0)) return res->status = INST_X_PAYLOAD;
    if (misplaced(&s, res)) return res->status = INST_X_OK;
    n = inst_plan_install(s.sys, s.nsys, s.dis, s.ndis, v, pv.variant, s.man_ok ? &s.man : NULL, ops, INST_OPS_MAX - 1,
                          &res->msg, res->blocker, &man);
    res->plan_rc = n;
    if (n < 0) return res->status = INST_X_PLAN;
    if ((n = plan_dnr(fs, 0, ops, n, res)) < 0) return res->status = INST_X_SNAPSHOT;
    res->nops = n;
    res->moves = count_moves(ops, n);
    if (n == 0) return res->status = INST_X_OK;
    if ((res->status = pre_checks(fs, ops, n, pl, res)) != INST_X_OK) return res->status;
    x.fs = fs; x.stop_after = stop_after; x.mutations = 0; x.committed = 0; x.res = res;
    return inst_run(&x, ops, n, &man, pl);
}

int inst_do_query(const InstFs *fs, InstResult *res) {
    static Snap s;
    res_init(res, 0);
    if (take_snapshot(fs, &s, res) < 0) return res->status = INST_X_SNAPSHOT;
    (void)misplaced(&s, res);                       /* the window says so before a button is clicked */
    return res->status = INST_X_OK;
}

int inst_do_remove(const InstFs *fs, long stop_after, InstResult *res) {
    static Snap s;
    static InstOp ops[INST_OPS_MAX];
    InstCtx x;
    int n = INST_E_MANIFEST;
    res_init(res, 1);
    if (take_snapshot(fs, &s, res) < 0) return res->status = INST_X_SNAPSHOT;
    if (misplaced(&s, res)) return res->status = INST_X_OK;
    if (s.man_ok)
        n = inst_plan_remove(s.sys, s.nsys, s.dis, s.ndis, &s.man, ops, INST_OPS_MAX - 1, &res->msg, res->blocker);
    if (n == INST_E_MANIFEST) {                     /* absent, unreadable or refused: plan without it */
        res->man_retried = s.man_ok;
        n = inst_plan_remove(s.sys, s.nsys, s.dis, s.ndis, NULL, ops, INST_OPS_MAX - 1, &res->msg, res->blocker);
    }
    res->plan_rc = n;
    if (n < 0) return res->status = INST_X_PLAN;
    if ((n = plan_dnr(fs, 1, ops, n, res)) < 0) return res->status = INST_X_SNAPSHOT;
    res->nops = n;
    res->moves = count_moves(ops, n);
    if (n == 0) return res->status = INST_X_OK;
    if ((res->status = pre_checks(fs, ops, n, NULL, res)) != INST_X_OK) return res->status;
    x.fs = fs; x.stop_after = stop_after; x.mutations = 0; x.committed = 0; x.res = res;
    return inst_run(&x, ops, n, NULL, NULL);
}

/* ---- messages ---- */

typedef struct { char *b; int cap, len; } Txt;

static void put(Txt *t, const char *s) {
    while (*s && t->len < t->cap - 1) t->b[t->len++] = *s++;
    t->b[t->len] = 0;
}

static void putn(Txt *t, long v) {
    char d[12];
    int n = 0;
    unsigned long u = v < 0 ? (unsigned long)(-(v + 1)) + 1u : (unsigned long)v;
    if (v < 0) put(t, "-");
    do { d[n++] = (char)('0' + (int)(u % 10)); u /= 10; } while (u && n < 11);
    while (n > 0) { char c[2]; c[0] = d[--n]; c[1] = 0; put(t, c); }
}

static void putq(Txt *t, const char *name) { put(t, "\""); put(t, name); put(t, "\""); }

static const char *vname(int variant) { return variant == INST_VAR_LITE ? "MoofTCP Lite" : "MoofTCP"; }

void inst_query_message(const InstResult *r, char *buf, int cap) {
    Txt t;
    t.b = buf; t.cap = cap; t.len = 0;
    if (cap <= 0) return;
    buf[0] = 0;
    if (r->status != INST_X_OK) {
        put(&t, "The System Folder could not be read (error "); putn(&t, r->oserr); put(&t, ").");
    } else if (r->msg == INST_BLOCKED_CPANELS) {
        put(&t, "There is a "); putq(&t, r->blocker);
        put(&t, " in the Control Panels folder. It belongs in the System Folder itself: drag it into the open System "
                "Folder window.");
    } else if (r->had == 1) {
        put(&t, "Installed now: "); put(&t, vname(r->old_variant));
        if (r->old_vstr[0]) { put(&t, " "); put(&t, r->old_vstr); }
        put(&t, r->old_variant == INST_VAR_LITE ? " (no DHCP)." : ".");
    } else if (r->had == 2) {
        put(&t, "An interrupted Install or Remove was found. Click Install or Remove to finish it.");
    } else {
        put(&t, "MoofTCP is not installed.");
    }
}

static const char *what(InstOpKind k) {
    switch (k) {
    case INST_MKDIR: return "creating the folder";
    case INST_RMDIR: return "removing the folder";
    case INST_MOVE: return "moving";
    case INST_WRITE_MANIFEST: case INST_WRITE_MOOF: case INST_WRITE_DNR: return "writing";
    default: return "deleting";
    }
}

int inst_message(const InstResult *r, const char *vers, char *buf, int cap) {
    Txt t;
    t.b = buf; t.cap = cap; t.len = 0;
    if (cap <= 0) return 0;
    buf[0] = 0;
    switch (r->status) {
    case INST_X_OK:
        break;
    case INST_X_PLAN:
        put(&t, "Internal error (plan "); putn(&t, r->plan_rc); put(&t, "). Nothing was changed.");
        return 0;
    case INST_X_SNAPSHOT:
        put(&t, "The System Folder could not be read (error "); putn(&t, r->oserr); put(&t, "). Nothing was changed.");
        return 0;
    case INST_X_NOSPACE:
        put(&t, "There is not enough free space on the startup disk (MoofTCP needs about 150K). Nothing was changed.");
        return 0;
    case INST_X_VOLLOCKED:
        put(&t, "The startup disk is locked. Nothing was changed.");
        return 0;
    case INST_X_PAYLOAD:
        put(&t, "This copy of the installer is damaged: the MoofTCP file inside it is missing. Nothing was changed.");
        return 0;
    default:                                         /* OSERR, CHANGED, PATH, STOPPED: op r->op_index */
        put(&t, "Step "); putn(&t, r->op_index + 1); put(&t, " of "); putn(&t, r->nops); put(&t, " (");
        put(&t, what(r->op_kind)); put(&t, " "); putq(&t, r->op_name); put(&t, ") stopped: ");
        if (r->status == INST_X_STOPPED) {
            put(&t, "debug stop after "); putn(&t, r->mutations); put(&t, " changes.");
        } else if (r->status == INST_X_CHANGED) {
            put(&t, "it changed while the installer was working.");
        } else if (r->status == INST_X_REFUSED) {
            put(&t, "refused: it is not a file this installer may change (internal error).");
        } else if (r->status == INST_X_PATH) {
            put(&t, "internal error (path).");
        } else if (r->oserr == INST_OS_FBSY && r->op_kind == INST_RMDIR) {
            put(&t, "the folder is not empty, so it was left in place. Everything else is done.");
            return 0;
        } else if (r->oserr == INST_OS_FBSY || r->oserr == INST_OS_OPWR || r->oserr == INST_OS_PERM) {
            put(&t, "the file is in use. Close the Control Panel and quit other programs, then run the installer again.");
        } else if (r->oserr == INST_OS_FLCKD) {
            put(&t, "the file is locked. Unlock it in the Finder (File > Get Info) and run the installer again.");
        } else if (r->oserr == INST_OS_VLCKD || r->oserr == INST_OS_WPR) {
            put(&t, "the disk is locked.");
        } else if (r->oserr == INST_OS_DSKFUL) {
            put(&t, "the disk is full.");
        } else {
            put(&t, "error "); putn(&t, r->oserr); put(&t, ".");
        }
        put(&t, r->committed == 0 ? " Nothing was changed."
                                                 : " Run Install or Remove again to finish or undo it.");
        return 0;
    }
    switch (r->msg) {
    case INST_ALREADY_INSTALLED:
        if (r->had == 1 && r->old_variant == r->variant) {
            put(&t, vname(r->variant)); put(&t, " is already installed (this version or a newer one). Nothing was changed.");
            if (r->old_vers == r->vers)
                put(&t, r->variant == INST_VAR_LITE ? " To install MoofTCP with DHCP instead, untick the Lite box and click Install."
                                                    : " To install MoofTCP Lite instead, tick the Lite box and click Install.");
        } else {                                     /* a newer version of the other variant: no downgrade */
            put(&t, "A newer "); put(&t, vname(r->had == 1 ? r->old_variant : r->variant));
            if (r->old_vstr[0]) { put(&t, " ("); put(&t, r->old_vstr); put(&t, ")"); }
            put(&t, " is already installed. Nothing was changed. To install this version instead, choose Remove, "
                    "restart, then Install.");
        }
        return 0;
    case INST_NOTHING_TO_REMOVE:
        put(&t, "MoofTCP is not installed, nothing to remove.");
        return 0;
    case INST_BLOCKED_LOCKED:
        put(&t, "The file "); putq(&t, r->blocker);
        put(&t, " is locked. Unlock it in the Finder (File > Get Info) and run the installer again. Nothing was changed.");
        return 0;
    case INST_BLOCKED_COLLISION:
        if (!is_trio_name(r->blocker)) {
            put(&t, "An item named "); putq(&t, r->blocker);
            put(&t, " is in the way; it was not made by this installer. Remove or rename it, then run the installer again. Nothing was changed.");
        } else if (r->remove) {
            put(&t, "There is a new "); putq(&t, r->blocker);
            put(&t, " in the System Folder. Remove it first so the original can be put back. Nothing was changed.");
        } else {
            put(&t, "A file named "); putq(&t, r->blocker);
            put(&t, " is already in the folder MacTCP (Disabled). Remove or rename it, then run the installer again. Nothing was changed.");
        }
        return 0;
    case INST_BLOCKED_CPANELS:
        put(&t, "There is a "); putq(&t, r->blocker);
        put(&t, " in the Control Panels folder. It belongs in the System Folder itself: drag it into the open System "
                "Folder window (to the Trash if one is there already), then run the installer again. Nothing was changed.");
        return 0;
    case INST_BLOCKED_TWICE:
        put(&t, "There are two files named "); putq(&t, r->blocker);
        put(&t, " in the System Folder and the folders in it. Remove the one you do not use, then run the installer again. Nothing was changed.");
        return 0;
    case INST_INSTALLED_PARKED_MACTCP:
    case INST_INSTALLED_NO_MACTCP:
    case INST_UPGRADED:
    case INST_SWITCHED: {
        int hint = 0;
        if (r->msg == INST_UPGRADED || r->msg == INST_SWITCHED) {
            put(&t, r->msg == INST_SWITCHED ? vname(r->old_variant) : "MoofTCP");
            put(&t, r->msg == INST_SWITCHED ? " was replaced by " : " was updated to ");
            put(&t, vname(r->variant)); put(&t, " "); put(&t, vers);
            put(&t, r->prefs ? "; your settings were kept." : ".");
            hint = r->variant == INST_VAR_LITE && r->prefs;       /* the old settings may say DHCP */
            if (hint) put(&t, " Lite has no DHCP: if you used it, set a fixed address in the control panel.");
        } else {
            put(&t, vname(r->variant)); put(&t, " "); put(&t, vers); put(&t, " is installed.");
        }
        if (r->moves && hint)                                    /* shorter, so the text fits a Str255 */
            put(&t, " MacTCP was moved into \"MacTCP (Disabled)\".");
        else if (r->moves)
            put(&t, " MacTCP was found and moved into the folder \"MacTCP (Disabled)\" in the System Folder; Remove puts it back.");
        else if (r->msg == INST_INSTALLED_NO_MACTCP && r->had != 1)    /* had 1: a repair of an interrupted write */
            put(&t, " No MacTCP was found, so nothing was moved.");
        put(&t, r->prefs ? " Restart to use MoofTCP."
                 : r->sys7 ? " After restarting, open MoofTCP in the System Folder to set the address."
                                                    : " After restarting, set the address in Control Panel > MoofTCP.");
        return 1;
    }
    case INST_ADDED_DNR:
        put(&t, "The file \"" INST_DNR_NAME "\" was added to the System Folder. Programs on System 7 need it to look up names. "
                "Restart to finish.");
        return 1;
    case INST_REMOVED_RESTORED:
        put(&t, "MoofTCP was removed and MacTCP was put back in the System Folder.");
        if (r->prefs) put(&t, " The file \"MoofTCP Prefs\" (your settings) was kept.");
        put(&t, " Restart to use MacTCP.");
        return 1;
    case INST_REMOVED_NO_MACTCP:
        put(&t, "MoofTCP was removed. No MacTCP parked by this installer was found, so none was put back.");
        if (r->prefs) put(&t, " The file \"MoofTCP Prefs\" (your settings) was kept.");
        put(&t, " Restart to finish.");
        return 1;
    }
    return 0;
}
