#ifndef NET_H
#define NET_H

#include <stddef.h>

/* Messages delivered to the main thread via net_poll(). */
enum {
    MSG_LINE = 1,    /* one NDJSON line from a stream (data = line) */
    MSG_STREAM_END,  /* a stream finished (code = HTTP status, or negative curl error) */
    MSG_HTTP         /* an async request finished (data = body, code as above) */
};

typedef struct Msg {
    int kind;
    int tag;         /* stream slot or request tag */
    int gen;         /* generation, used to drop stale messages */
    long code;
    char *data;
    size_t len;
    struct Msg *next;
} Msg;

#define NET_MAX_STREAMS 4

int  net_init(void);
void net_exit(void);
void net_set_token(const char *token);

#define NET_TAG_PING (-100) /* internal keep-alive requests; never delivered */

/* Call every frame: while `active`, keeps the API connection warm with a light request
 * every 25 s of idle time. net_warm_up() opens it right away (e.g. when a game starts). */
void net_keepalive(int active);
void net_warm_up(void);

/* Fire-and-forget request; result arrives as MSG_HTTP. body is form-urlencoded, or JSON when it starts
 * with '{' (may be NULL). path is a Lichess API path, a full https:// URL (never gets the token), or
 * "!/api/..." for a Lichess path sent without the token. */
void net_request(int tag, int gen, const char *method, const char *path, const char *body);

/* Start a long-lived NDJSON stream in slot `tag` (stops any previous one). Returns its gen. */
int  net_stream_start(int tag, const char *method, const char *path, const char *body);
void net_stream_stop(int tag);
int  net_stream_active(int tag);

Msg *net_poll(void);
void msg_free(Msg *m);

/* Thread-safe diagnostic log: SD:/3ds/lichess3ds/log.txt (rewritten each launch, never holds the token). */
void applog_open(void);
void applog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void applog_close(void);

#endif
