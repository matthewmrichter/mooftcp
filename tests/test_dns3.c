/* test_dns3.c - name servers by domain (mt_dns_set_routes): which server each send goes to, the
 * rotation through backups on retransmission, which sources answers are taken from, and the
 * validation of the rows. */
#include "dnsb.h"

#define S1 0xC0A83236u          /* 192.168.50.54 */
#define S2 0xC0A83237u          /* 192.168.50.55 */
#define S3 0xC0A83238u          /* 192.168.50.56 */

static mt_dns_route row(mt_ip4 a, const char *dom) {
    mt_dns_route r;
    memset(&r, 0, sizeof r);
    r.server = a;
    strcpy(r.domain, dom);
    return r;
}

/* A stack with T_DNS as the default server and `domain` as the search domain, ARP for S1..S3. */
static mt_stack *setup3(fake_link *fl, const char *domain) {
    mt_stack *s = setup(fl, domain);
    mt_arp_insert(s, S1, T_PEER_MAC, 0);
    mt_arp_insert(s, S2, T_PEER_MAC, 0);
    mt_arp_insert(s, S3, T_PEER_MAC, 0);
    return s;
}

/* Start an A query for name and return the server its first send went to. */
static mt_ip4 first_dst(mt_stack *s, fake_link *fl, const char *name, mt_dns_result *r, got *g,
                        qv *q) {
    fake_clear(fl);
    T_EQ(mt_dns_query(s, name, MT_DNS_Q_A, r, on_done, g, 0), MT_DNS_IN_PROGRESS);
    get_q(fl, 0, q);
    return q->dst;
}

static void test_dns3_longest_match(void) {
    fake_link fl; mt_stack *s = setup3(&fl, NULL);
    mt_dns_route rr[3];
    mt_dns_result r1, r2, r3, r4, r5; got g = {0}; qv q;
    rr[0] = row(S1, "example.com");
    rr[1] = row(S2, "corp.example.com");
    rr[2] = row(S3, "lan");
    T_EQ(mt_dns_set_routes(s, rr, 3), 3);
    T_EQ(first_dst(s, &fl, "a.corp.example.com", &r1, &g, &q), S2);   /* longest wins */
    T_EQ(first_dst(s, &fl, "www.example.com", &r2, &g, &q), S1);
    T_EQ(first_dst(s, &fl, "nas.LAN", &r3, &g, &q), S3);               /* case ignored */
    T_EQ(first_dst(s, &fl, "en.wikipedia.org", &r4, &g, &q), T_DNS);   /* no row: default */
    /* a label boundary is required: "notexample.com" is not in example.com */
    mt_dns_cancel(s, &r1); mt_dns_cancel(s, &r2);
    T_EQ(first_dst(s, &fl, "notexample.com", &r5, &g, &q), T_DNS);
    T_CHECK(strcmp(q.name, "notexample.com") == 0);
}

static void test_dns3_search_domain_counts(void) {   /* the asked name includes the search domain */
    fake_link fl; mt_stack *s = setup3(&fl, "lan");
    mt_dns_route rr[1];
    mt_dns_result r; got g = {0}; qv q; mt_ifconfig c;
    mt_get_config(s, &c);
    c.dns = 0;                                     /* a search domain, no default server */
    mt_set_config(s, &c);
    rr[0] = row(S1, "lan");
    T_EQ(mt_dns_set_routes(s, rr, 1), 1);
    T_EQ(first_dst(s, &fl, "nas", &r, &g, &q), S1);
    T_CHECK(strcmp(q.name, "nas.lan") == 0);
}

static void test_dns3_rotation(void) {             /* retransmissions go to the next server */
    fake_link fl; mt_stack *s = setup3(&fl, NULL);
    mt_dns_route rr[2];
    mt_dns_result r; got g = {0}; qv q;
    rr[0] = row(S1, "example.com");
    rr[1] = row(S2, ".");                          /* every name */
    T_EQ(mt_dns_set_routes(s, rr, 2), 2);
    T_EQ(first_dst(s, &fl, "www.example.com", &r, &g, &q), S1);
    mt_tick(s, 2000);
    T_EQ(fl.n, 2); get_q(&fl, 1, &q); T_EQ(q.dst, S2);
    mt_tick(s, 6000);
    T_EQ(fl.n, 3); get_q(&fl, 2, &q); T_EQ(q.dst, T_DNS);
    mt_tick(s, 14000);
    T_EQ(g.n, 1); T_EQ(g.r.status, MT_DNS_TIMEOUT);
    /* one server only: every send goes to it */
    mt_dns_set_routes(s, NULL, 0);
    T_EQ(first_dst(s, &fl, "www.example.com", &r, &g, &q), T_DNS);
    mt_tick(s, 2000); mt_tick(s, 6000);
    T_EQ(fl.n, 3);
    get_q(&fl, 1, &q); T_EQ(q.dst, T_DNS);
    get_q(&fl, 2, &q); T_EQ(q.dst, T_DNS);
}

static void test_dns3_default_row_ties_first(void) {
    fake_link fl; mt_stack *s = setup3(&fl, "example.com");
    mt_dns_route rr[2];
    mt_dns_result r; got g = {0}; qv q;
    rr[0] = row(S1, "example.com");                /* same domain as the default row */
    rr[1] = row(S2, "example.com");
    T_EQ(mt_dns_set_routes(s, rr, 2), 2);
    T_EQ(first_dst(s, &fl, "www.example.com", &r, &g, &q), T_DNS);
    mt_tick(s, 2000); get_q(&fl, 1, &q); T_EQ(q.dst, S1);
    mt_tick(s, 6000); get_q(&fl, 2, &q); T_EQ(q.dst, S2);
}

static void test_dns3_dedup(void) {                /* a server listed twice is asked once per round */
    fake_link fl; mt_stack *s = setup3(&fl, NULL);
    mt_dns_route rr[2];
    mt_dns_result r; got g = {0}; qv q;
    rr[0] = row(T_DNS, "example.com");
    rr[1] = row(S1, ".");
    T_EQ(mt_dns_set_routes(s, rr, 2), 2);
    T_EQ(first_dst(s, &fl, "www.example.com", &r, &g, &q), T_DNS);
    mt_tick(s, 2000); get_q(&fl, 1, &q); T_EQ(q.dst, S1);
    mt_tick(s, 6000); get_q(&fl, 2, &q); T_EQ(q.dst, T_DNS);   /* wraps: T_DNS, S1 */
}

static void test_dns3_answer_sources(void) {
    fake_link fl; mt_stack *s = setup3(&fl, NULL);
    mt_dns_route rr[1];
    mt_dns_result r; got g = {0}; qv q; pkt p;
    rr[0] = row(S1, "example.com");
    T_EQ(mt_dns_set_routes(s, rr, 1), 1);
    T_EQ(first_dst(s, &fl, "www.example.com", &r, &g, &q), S1);
    begin(&p, q.id, 0x8180, q.name, 1);
    count_an(&p, 1); rr_a(&p, 300, 0x01020304u);
    deliver(s, &q, S3, 53, &p, 10);                /* not a configured server: ignored */
    T_EQ(g.n, 0);
    deliver(s, &q, T_DNS, 53, &p, 20);             /* the default server: accepted (late backup) */
    T_EQ(g.n, 1); T_EQ(g.r.status, MT_DNS_OK); T_EQ(g.r.addr[0], 0x01020304u);
    /* answered by the row's own server */
    T_EQ(first_dst(s, &fl, "ftp.example.com", &r, &g, &q), S1);
    begin(&p, q.id, 0x8180, q.name, 1);
    count_an(&p, 1); rr_a(&p, 300, 0x05060708u);
    deliver(s, &q, S1, 53, &p, 30);
    T_EQ(g.n, 2); T_EQ(g.r.addr[0], 0x05060708u);
}

static void test_dns3_routes_without_default(void) {
    fake_link fl; mt_stack *s = tstack_new(&fl, T_ME);
    mt_dns_route rr[1];
    mt_dns_result r; got g = {0}; qv q;
    mt_arp_insert(s, S1, T_PEER_MAC, 0);
    T_EQ(mt_dns_query(s, "www.example.com", MT_DNS_Q_A, &r, on_done, &g, 0), -MT_DNS_NO_SERVER);
    rr[0] = row(S1, "example.com");
    T_EQ(mt_dns_set_routes(s, rr, 1), 1);
    T_EQ(first_dst(s, &fl, "www.example.com", &r, &g, &q), S1);
    fake_clear(&fl);
    T_EQ(mt_dns_query(s, "en.wikipedia.org", MT_DNS_Q_A, &r, on_done, &g, 0), -MT_DNS_NO_SERVER);
    T_EQ(fl.n, 0);
}

static void test_dns3_ptr_routes(void) {           /* reverse zones can have their own server */
    fake_link fl; mt_stack *s = setup3(&fl, NULL);
    mt_dns_route rr[1];
    char nb[64]; qv q;
    rr[0] = row(S1, "168.192.in-addr.arpa");
    T_EQ(mt_dns_set_routes(s, rr, 1), 1);
    T_EQ(mt_dns_ptr(s, 0xC0A80101u, nb, sizeof nb, NULL, NULL, 0), MT_DNS_IN_PROGRESS);
    get_q(&fl, 0, &q);
    T_EQ(q.dst, S1);
}

static void test_dns3_set_validation(void) {
    fake_link fl; mt_stack *s = setup3(&fl, NULL);
    mt_dns_route rr[6], got_r[MT_DNS_ROUTES];
    rr[0] = row(0, "a.example");                   /* no server */
    rr[1] = row(0x7F000001u, "b.example");         /* 127/8 */
    rr[2] = row(0xE0000001u, "c.example");         /* multicast */
    rr[3] = row(S1, "bad name");                   /* not a host name */
    rr[4] = row(S2, "lan.");                       /* trailing dot dropped */
    rr[5] = row(S3, ".");                          /* "." = every name, stored as "" */
    T_EQ(mt_dns_set_routes(s, rr, 6), 2);
    T_EQ(mt_dns_get_routes(s, got_r), 2);
    T_EQ(got_r[0].server, S2); T_CHECK(strcmp(got_r[0].domain, "lan") == 0);
    T_EQ(got_r[1].server, S3); T_CHECK(got_r[1].domain[0] == 0);
    /* at most MT_DNS_ROUTES are kept */
    rr[0] = row(S1, "a"); rr[1] = row(S2, "b"); rr[2] = row(S3, "c"); rr[3] = row(S1, "d");
    T_EQ(mt_dns_set_routes(s, rr, 4), MT_DNS_ROUTES);
    T_EQ(mt_dns_get_routes(s, NULL), MT_DNS_ROUTES);
    /* a domain of 64 characters (no NUL in the array) is skipped */
    memset(&rr[0], 0, sizeof rr[0]);
    rr[0].server = S1;
    memset(rr[0].domain, 'a', sizeof rr[0].domain);
    T_EQ(mt_dns_set_routes(s, rr, 1), 0);
}

static void test_dns3_change_midway(void) {        /* new rows apply to the next retransmission */
    fake_link fl; mt_stack *s = setup3(&fl, NULL);
    mt_dns_route rr[1];
    mt_dns_result r; got g = {0}; qv q;
    T_EQ(first_dst(s, &fl, "www.example.com", &r, &g, &q), T_DNS);
    rr[0] = row(S1, "example.com");
    mt_dns_set_routes(s, rr, 1);
    mt_tick(s, 2000);                              /* send 2 of [S1, T_DNS] */
    get_q(&fl, 1, &q); T_EQ(q.dst, T_DNS);
    mt_tick(s, 6000);                              /* send 3 wraps to S1 */
    get_q(&fl, 2, &q); T_EQ(q.dst, S1);
}

T_MAIN(test_dns3_longest_match, test_dns3_search_domain_counts, test_dns3_rotation,
       test_dns3_default_row_ties_first, test_dns3_dedup, test_dns3_answer_sources,
       test_dns3_routes_without_default, test_dns3_ptr_routes, test_dns3_set_validation,
       test_dns3_change_midway)
