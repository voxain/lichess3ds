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

/* Fire-and-forget request; result arrives as MSG_HTTP. body is form-urlencoded (may be NULL). */
void net_request(int tag, int gen, const char *method, const char *path, const char *body);

/* Start a long-lived NDJSON stream in slot `tag` (stops any previous one). Returns its gen. */
int  net_stream_start(int tag, const char *method, const char *path, const char *body);
void net_stream_stop(int tag);
int  net_stream_active(int tag);

Msg *net_poll(void);
void msg_free(Msg *m);

#endif
