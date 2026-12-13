#include "net.h"

#include <3ds.h>
#include <curl/curl.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>

#define API_BASE    "https://lichess.org"
#define CA_PATH     "romfs:/cacert.pem"
#define USER_AGENT  "lichess3ds/0.1 (Nintendo 3DS homebrew)"
#define SOC_SIZE    0x100000
#define STACK_SIZE  0x20000

/* ---------- small growable buffer ---------- */

typedef struct { char *p; size_t len, cap; } Buf;

static int buf_add(Buf *b, const char *d, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 1024;
        while (nc < b->len + n + 1) nc *= 2;
        char *np = realloc(b->p, nc);
        if (!np) return 0;
        b->p = np;
        b->cap = nc;
    }
    memcpy(b->p + b->len, d, n);
    b->len += n;
    b->p[b->len] = 0;
    return 1;
}

static char *dupn(const char *s, size_t n)
{
    char *r = malloc(n + 1);
    if (r) { memcpy(r, s, n); r[n] = 0; }
    return r;
}

/* ---------- diagnostic log ---------- */

#define LOG_DIR  "sdmc:/3ds/lichess3ds"
#define LOG_PATH LOG_DIR "/log.txt"

static FILE *g_log;
static LightLock g_loglock;

void applog_open(void)
{
    LightLock_Init(&g_loglock);
    mkdir("sdmc:/3ds", 0777);
    mkdir(LOG_DIR, 0777);
    g_log = fopen(LOG_PATH, "w");
}

void applog(const char *fmt, ...)
{
    if (!g_log) return;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    LightLock_Lock(&g_loglock);
    fprintf(g_log, "[%8llu] %s\n", (unsigned long long)osGetTime() % 100000000ULL, line);
    fflush(g_log); /* survive a crash right after this line */
    LightLock_Unlock(&g_loglock);
}

void applog_close(void)
{
    if (g_log) { fclose(g_log); g_log = NULL; }
}

/* ---------- globals ---------- */

static u32 *g_soc_buf;
static char g_auth[200];
static s32 g_prio = 0x31;
static int g_core = -2;

static LightLock g_qlock;
static Msg *g_qhead, *g_qtail;

/* Shared between all handles: TLS session cache (lets new connections resume instead of
 * doing a full handshake + certificate check) and DNS cache. */
static CURLSH *g_share;
static LightLock g_share_locks[CURL_LOCK_DATA_LAST];
static volatile u64 g_last_request;   /* osGetTime() of the last finished worker request */
static volatile int g_worker_busy;

static void share_lock(CURL *h, curl_lock_data d, curl_lock_access a, void *u)
{
    (void)h; (void)a; (void)u;
    if (d >= 0 && d < CURL_LOCK_DATA_LAST) LightLock_Lock(&g_share_locks[d]);
}

static void share_unlock(CURL *h, curl_lock_data d, void *u)
{
    (void)h; (void)u;
    if (d >= 0 && d < CURL_LOCK_DATA_LAST) LightLock_Unlock(&g_share_locks[d]);
}

static void push_msg(int kind, int tag, int gen, long code, char *data, size_t len)
{
    Msg *m = calloc(1, sizeof *m);
    if (!m) { free(data); return; }
    m->kind = kind; m->tag = tag; m->gen = gen; m->code = code;
    m->data = data; m->len = len;
    LightLock_Lock(&g_qlock);
    if (g_qtail) g_qtail->next = m; else g_qhead = m;
    g_qtail = m;
    LightLock_Unlock(&g_qlock);
}

void msg_free(Msg *m)
{
    if (!m) return;
    free(m->data);
    free(m);
}

static Thread spawn(ThreadFunc fn, void *arg)
{
    Thread t = NULL;
    if (g_core != -2) t = threadCreate(fn, arg, STACK_SIZE, g_prio, g_core, false);
    if (!t) t = threadCreate(fn, arg, STACK_SIZE, g_prio, -2, false);
    return t;
}

/* ---------- curl helpers ---------- */

/* Paths starting with "https://" are full URLs (e.g. api.chess.com); everything else is a
 * Lichess API path. The Lichess token is only ever sent to lichess.org. */
static int is_lichess(const char *path)
{
    if (path[0] == '!') return 0; /* "!/api/..." = Lichess path sent without the token */
    return strncmp(path, "http", 4) != 0 || strncmp(path, API_BASE "/", sizeof(API_BASE)) == 0;
}

static struct curl_slist *make_headers(const char *accept, const char *path)
{
    struct curl_slist *h = NULL;
    if (g_auth[0] && is_lichess(path)) h = curl_slist_append(h, g_auth);
    if (accept) h = curl_slist_append(h, accept);
    return h;
}

static void setup_handle(CURL *c, const char *method, const char *path, const char *body,
                         struct curl_slist *hdrs)
{
    char url[512];
    if (path[0] == '!') path++;
    if (!strncmp(path, "http", 4)) snprintf(url, sizeof url, "%s", path);
    else snprintf(url, sizeof url, "%s%s", API_BASE, path);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(c, CURLOPT_CAINFO, CA_PATH);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 16384L); /* keep per-connection buffers small */
    if (g_share) curl_easy_setopt(c, CURLOPT_SHARE, g_share);
    curl_easy_setopt(c, CURLOPT_DNS_CACHE_TIMEOUT, 3600L);
    curl_easy_setopt(c, CURLOPT_MAXAGE_CONN, 300L);     /* keep idle connections for reuse */
    curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(c, CURLOPT_TCP_KEEPIDLE, 20L);
    curl_easy_setopt(c, CURLOPT_TCP_KEEPINTVL, 10L);
    if (!strcmp(method, "POST")) {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_COPYPOSTFIELDS, body ? body : "");
    } else if (!strcmp(method, "GET")) {
        curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
    } else {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    }
}

static size_t write_buf(char *d, size_t sz, size_t n, void *ud)
{
    return buf_add((Buf *)ud, d, sz * n) ? sz * n : 0;
}

/* ---------- async request worker ---------- */

typedef struct Job {
    int tag, gen;
    char method[8];
    char path[256];
    char *body;
    struct Job *next;
} Job;

static Job *g_jhead, *g_jtail;
static LightLock g_jlock;
static LightEvent g_jev;
static volatile int g_quit;
static Thread g_worker;

static void worker_main(void *arg)
{
    (void)arg;
    CURL *c = curl_easy_init();
    while (!g_quit) {
        LightEvent_Wait(&g_jev);
        for (;;) {
            LightLock_Lock(&g_jlock);
            Job *j = g_jhead;
            if (j) { g_jhead = j->next; if (!g_jhead) g_jtail = NULL; }
            LightLock_Unlock(&g_jlock);
            if (!j) break;

            Buf b = {0};
            long code = 0;
            g_worker_busy = 1;
            if (c) {
                curl_easy_reset(c);
                struct curl_slist *h = make_headers("Accept: application/json", j->path);
                if (j->body && j->body[0] == '{') h = curl_slist_append(h, "Content-Type: application/json");
                setup_handle(c, j->method, j->path, j->body, h);
                curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_buf);
                curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
                curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
                u64 t0 = osGetTime();
                CURLcode rc = curl_easy_perform(c);
                curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
                {
                    double dns = 0, tcp = 0, tls = 0, total = 0;
                    long fresh = 0;
                    curl_easy_getinfo(c, CURLINFO_NAMELOOKUP_TIME, &dns);
                    curl_easy_getinfo(c, CURLINFO_CONNECT_TIME, &tcp);
                    curl_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &tls);
                    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &total);
                    curl_easy_getinfo(c, CURLINFO_NUM_CONNECTS, &fresh);
                    applog("http %s %s -> %ld in %llums (%s; dns %d, tcp %d, tls %d, total %d ms)",
                           j->method, j->path, code, (unsigned long long)(osGetTime() - t0),
                           fresh ? "new connection" : "reused connection",
                           (int)(dns * 1000), (int)(tcp * 1000), (int)(tls * 1000), (int)(total * 1000));
                }
                if (rc != CURLE_OK) {
                    code = -(long)rc;
                    free(b.p);
                    const char *e = curl_easy_strerror(rc);
                    b.p = dupn(e, strlen(e));
                    b.len = strlen(e);
                }
                curl_slist_free_all(h);
            } else {
                code = -1;
            }
            g_last_request = osGetTime();
            g_worker_busy = 0;
            if (j->tag == NET_TAG_PING) free(b.p);
            else push_msg(MSG_HTTP, j->tag, j->gen, code, b.p, b.len);
            free(j->body);
            free(j);
            if (g_quit) break;
        }
    }
    if (c) curl_easy_cleanup(c);
}

void net_request(int tag, int gen, const char *method, const char *path, const char *body)
{
    Job *j = calloc(1, sizeof *j);
    if (!j) return;
    j->tag = tag;
    j->gen = gen;
    snprintf(j->method, sizeof j->method, "%s", method);
    snprintf(j->path, sizeof j->path, "%s", path);
    j->body = body ? dupn(body, strlen(body)) : NULL;
    LightLock_Lock(&g_jlock);
    if (g_jtail) g_jtail->next = j; else g_jhead = j;
    g_jtail = j;
    LightLock_Unlock(&g_jlock);
    LightEvent_Signal(&g_jev);
}

/* ---------- streams ---------- */

typedef struct Stream {
    int tag, gen;
    volatile int stop;
    volatile int done;
    Thread th;
    char method[8];
    char path[256];
    char *body;
    Buf line;
    struct Stream *next; /* graveyard link */
} Stream;

static Stream *g_slots[NET_MAX_STREAMS];
static Stream *g_graveyard;
static int g_gen_counter;

static size_t stream_write(char *d, size_t sz, size_t n, void *ud)
{
    Stream *s = ud;
    size_t total = sz * n, i = 0;
    if (s->stop) return 0;
    while (i < total) {
        char *nl = memchr(d + i, '\n', total - i);
        size_t chunk = nl ? (size_t)(nl - (d + i)) : total - i;
        if (chunk && !buf_add(&s->line, d + i, chunk)) return 0;
        i += chunk;
        if (nl) {
            i++; /* skip '\n' */
            size_t len = s->line.len;
            while (len && (s->line.p[len - 1] == '\r' || s->line.p[len - 1] == ' ')) len--;
            if (len) push_msg(MSG_LINE, s->tag, s->gen, 0, dupn(s->line.p, len), len);
            s->line.len = 0;
        }
    }
    return total;
}

static int stream_progress(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    return ((Stream *)ud)->stop ? 1 : 0;
}

static void stream_main(void *arg)
{
    Stream *s = arg;
    long code = 0;
    char *err = NULL;
    CURL *c = curl_easy_init();
    if (c) {
        struct curl_slist *h = make_headers("Accept: application/x-ndjson", s->path);
        setup_handle(c, s->method, s->path, s->body, h);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, stream_write);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, s);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, stream_progress);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, s);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        /* Lichess sends keep-alive newlines every few seconds; 60s of silence = dead link. */
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
        applog("stream %d %s: start", s->tag, s->path);
        CURLcode rc = curl_easy_perform(c);
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        if (rc != CURLE_OK) {
            code = -(long)rc;
            const char *e = curl_easy_strerror(rc);
            err = dupn(e, strlen(e));
        }
        applog("stream %d %s: ended, code %ld%s", s->tag, s->path, code, s->stop ? " (stopped)" : "");
        curl_slist_free_all(h);
        curl_easy_cleanup(c);
    } else {
        code = -1;
    }
    if (!s->stop) {
        if (s->line.len) push_msg(MSG_LINE, s->tag, s->gen, 0, dupn(s->line.p, s->line.len), s->line.len);
        push_msg(MSG_STREAM_END, s->tag, s->gen, code, err, err ? strlen(err) : 0);
    } else {
        free(err);
    }
    s->done = 1;
}

static void stream_free(Stream *s)
{
    threadJoin(s->th, U64_MAX);
    threadFree(s->th);
    free(s->body);
    free(s->line.p);
    free(s);
}

static void reap(int wait)
{
    Stream **pp = &g_graveyard;
    while (*pp) {
        Stream *s = *pp;
        if (s->done || wait) {
            *pp = s->next;
            stream_free(s);
        } else {
            pp = &s->next;
        }
    }
}

void net_stream_stop(int tag)
{
    if (tag < 0 || tag >= NET_MAX_STREAMS || !g_slots[tag]) return;
    Stream *s = g_slots[tag];
    g_slots[tag] = NULL;
    s->stop = 1;
    s->next = g_graveyard; /* joined later, without blocking the UI */
    g_graveyard = s;
}

int net_stream_start(int tag, const char *method, const char *path, const char *body)
{
    if (tag < 0 || tag >= NET_MAX_STREAMS) return -1;
    net_stream_stop(tag);
    Stream *s = calloc(1, sizeof *s);
    if (!s) return -1;
    s->tag = tag;
    s->gen = ++g_gen_counter;
    snprintf(s->method, sizeof s->method, "%s", method);
    snprintf(s->path, sizeof s->path, "%s", path);
    s->body = body ? dupn(body, strlen(body)) : NULL;
    s->th = spawn(stream_main, s);
    if (!s->th) {
        free(s->body);
        free(s);
        push_msg(MSG_STREAM_END, tag, g_gen_counter, -1, dupn("thread create failed", 20), 20);
        return g_gen_counter;
    }
    g_slots[tag] = s;
    return s->gen;
}

int net_stream_active(int tag)
{
    return tag >= 0 && tag < NET_MAX_STREAMS && g_slots[tag] && !g_slots[tag]->done;
}

void net_keepalive(int active)
{
    /* Keeps the request connection warm while a game is on, so a move doesn't pay for a
     * fresh TCP + TLS handshake (about a second on 3DS hardware). */
    if (!active || g_worker_busy || g_jhead) return;
    if (osGetTime() - g_last_request < 25000) return;
    g_last_request = osGetTime();
    net_request(NET_TAG_PING, 0, "GET", "/api/account", NULL);
}

void net_warm_up(void)
{
    if (!g_worker_busy && !g_jhead && osGetTime() - g_last_request > 5000) {
        g_last_request = osGetTime();
        net_request(NET_TAG_PING, 0, "GET", "/api/account", NULL);
    }
}

Msg *net_poll(void)
{
    reap(0);
    LightLock_Lock(&g_qlock);
    Msg *m = g_qhead;
    if (m) { g_qhead = m->next; if (!g_qhead) g_qtail = NULL; m->next = NULL; }
    LightLock_Unlock(&g_qlock);
    return m;
}

/* ---------- init / exit ---------- */

void net_set_token(const char *token)
{
    if (token && token[0]) snprintf(g_auth, sizeof g_auth, "Authorization: Bearer %s", token);
    else g_auth[0] = 0;
}

int net_init(void)
{
    LightLock_Init(&g_qlock);
    LightLock_Init(&g_jlock);
    LightEvent_Init(&g_jev, RESET_ONESHOT);

    g_soc_buf = memalign(0x1000, SOC_SIZE);
    if (!g_soc_buf) return -1;
    Result rc = socInit(g_soc_buf, SOC_SIZE);
    applog("socInit: 0x%08lX", (unsigned long)rc);
    if (R_FAILED(rc)) return -2;
    /* Some mbedTLS builds pull entropy from these services; harmless if unused. */
    rc = sslcInit(0);
    applog("sslcInit: 0x%08lX", (unsigned long)rc);
    rc = psInit();
    applog("psInit: 0x%08lX", (unsigned long)rc);

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return -3;
    applog("curl: %s", curl_version());
    for (int i = 0; i < CURL_LOCK_DATA_LAST; i++) LightLock_Init(&g_share_locks[i]);
    g_share = curl_share_init();
    if (g_share) {
        curl_share_setopt(g_share, CURLSHOPT_LOCKFUNC, share_lock);
        curl_share_setopt(g_share, CURLSHOPT_UNLOCKFUNC, share_unlock);
        curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
        curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
    }

    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* Network threads run at HIGHER priority than the UI: they sleep in socket waits almost all
     * the time, but when data arrives they must not wait for the render loop to yield. At a lower
     * priority a busy frame loop starved them, delaying moves and game updates by seconds. */
    g_prio = prio > 0x19 ? prio - 1 : 0x18;
    g_core = -2; /* same core as the app: the safe default for both .3dsx and .cia */

    g_worker = spawn(worker_main, NULL);
    applog("worker thread: %s", g_worker ? "ok" : "FAILED");
    return g_worker ? 0 : -4;
}

void net_exit(void)
{
    for (int i = 0; i < NET_MAX_STREAMS; i++) net_stream_stop(i);
    reap(1);
    if (g_worker) {
        g_quit = 1;
        LightEvent_Signal(&g_jev);
        threadJoin(g_worker, U64_MAX);
        threadFree(g_worker);
        g_worker = NULL;
    }
    Msg *m;
    while ((m = net_poll())) msg_free(m);
    if (g_share) { curl_share_cleanup(g_share); g_share = NULL; }
    curl_global_cleanup();
    psExit();
    sslcExit();
    socExit();
    free(g_soc_buf);
}
