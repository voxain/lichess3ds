#include "json.h"

#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 64

typedef struct { const char *s; } Parser;

static void skip_ws(Parser *p)
{
    while (*p->s == ' ' || *p->s == '\t' || *p->s == '\n' || *p->s == '\r') p->s++;
}

static JNode *new_node(JType t)
{
    JNode *n = calloc(1, sizeof *n);
    if (n) n->type = t;
    return n;
}

void json_free(JNode *n)
{
    while (n) {
        JNode *next = n->next;
        json_free(n->child);
        free(n->key);
        free(n->str);
        free(n);
        n = next;
    }
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int read_hex4(const char *s, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hexval(s[i]);
        if (h < 0) return 0;
        v = (v << 4) | (unsigned)h;
    }
    *out = v;
    return 1;
}

static char *put_utf8(char *o, unsigned cp)
{
    if (cp < 0x80) { *o++ = (char)cp; }
    else if (cp < 0x800) { *o++ = (char)(0xC0 | (cp >> 6)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        *o++ = (char)(0xE0 | (cp >> 12));
        *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *o++ = (char)(0x80 | (cp & 0x3F));
    } else {
        *o++ = (char)(0xF0 | (cp >> 18));
        *o++ = (char)(0x80 | ((cp >> 12) & 0x3F));
        *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *o++ = (char)(0x80 | (cp & 0x3F));
    }
    return o;
}

/* p->s points at the opening quote. Decoded output is never longer than the raw text. */
static char *parse_string(Parser *p)
{
    const char *s = p->s + 1;
    const char *e = s;
    while (*e && *e != '"') {
        if (*e == '\\') { e++; if (!*e) return NULL; }
        e++;
    }
    if (*e != '"') return NULL;

    char *out = malloc((size_t)(e - s) + 1);
    if (!out) return NULL;
    char *o = out;
    while (s < e) {
        if (*s != '\\') { *o++ = *s++; continue; }
        s++;
        switch (*s) {
        case '"': *o++ = '"'; s++; break;
        case '\\': *o++ = '\\'; s++; break;
        case '/': *o++ = '/'; s++; break;
        case 'b': *o++ = '\b'; s++; break;
        case 'f': *o++ = '\f'; s++; break;
        case 'n': *o++ = '\n'; s++; break;
        case 'r': *o++ = '\r'; s++; break;
        case 't': *o++ = '\t'; s++; break;
        case 'u': {
            unsigned cp;
            if (e - s < 5 || !read_hex4(s + 1, &cp)) { free(out); return NULL; }
            s += 5;
            if (cp >= 0xD800 && cp <= 0xDBFF && e - s >= 6 && s[0] == '\\' && s[1] == 'u') {
                unsigned lo;
                if (read_hex4(s + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    s += 6;
                }
            }
            if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD; /* lone surrogate */
            o = put_utf8(o, cp);
            break;
        }
        default: free(out); return NULL;
        }
    }
    *o = 0;
    p->s = e + 1;
    return out;
}

static JNode *parse_value(Parser *p, int depth);

static JNode *parse_container(Parser *p, int depth, int is_obj)
{
    JNode *n = new_node(is_obj ? J_OBJ : J_ARR);
    if (!n) return NULL;
    char close = is_obj ? '}' : ']';
    JNode *tail = NULL;
    p->s++;
    skip_ws(p);
    if (*p->s == close) { p->s++; return n; }
    for (;;) {
        char *key = NULL;
        skip_ws(p);
        if (is_obj) {
            if (*p->s != '"' || !(key = parse_string(p))) goto fail;
            skip_ws(p);
            if (*p->s != ':') { free(key); goto fail; }
            p->s++;
        }
        JNode *v = parse_value(p, depth + 1);
        if (!v) { free(key); goto fail; }
        v->key = key;
        if (tail) tail->next = v; else n->child = v;
        tail = v;
        skip_ws(p);
        if (*p->s == ',') { p->s++; continue; }
        if (*p->s == close) { p->s++; return n; }
        goto fail;
    }
fail:
    json_free(n);
    return NULL;
}

static JNode *parse_value(Parser *p, int depth)
{
    if (depth > MAX_DEPTH) return NULL;
    skip_ws(p);
    char c = *p->s;
    if (c == '{') return parse_container(p, depth, 1);
    if (c == '[') return parse_container(p, depth, 0);
    if (c == '"') {
        char *s = parse_string(p);
        if (!s) return NULL;
        JNode *n = new_node(J_STR);
        if (!n) { free(s); return NULL; }
        n->str = s;
        return n;
    }
    if (!strncmp(p->s, "true", 4))  { p->s += 4; JNode *n = new_node(J_BOOL); if (n) n->b = 1; return n; }
    if (!strncmp(p->s, "false", 5)) { p->s += 5; return new_node(J_BOOL); }
    if (!strncmp(p->s, "null", 4))  { p->s += 4; return new_node(J_NULL); }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char *end;
        double d = strtod(p->s, &end);
        if (end == p->s) return NULL;
        p->s = end;
        JNode *n = new_node(J_NUM);
        if (n) n->num = d;
        return n;
    }
    return NULL;
}

JNode *json_parse(const char *text)
{
    if (!text) return NULL;
    Parser p = { text };
    JNode *n = parse_value(&p, 0);
    if (!n) return NULL;
    skip_ws(&p);
    if (*p.s) { json_free(n); return NULL; }
    return n;
}

JNode *json_get(const JNode *obj, const char *key)
{
    if (!obj || obj->type != J_OBJ) return NULL;
    for (JNode *c = obj->child; c; c = c->next)
        if (c->key && !strcmp(c->key, key)) return c;
    return NULL;
}

const char *json_str(const JNode *obj, const char *key, const char *def)
{
    JNode *n = json_get(obj, key);
    return (n && n->type == J_STR) ? n->str : def;
}

double json_num(const JNode *obj, const char *key, double def)
{
    JNode *n = json_get(obj, key);
    return (n && n->type == J_NUM) ? n->num : def;
}

int json_bool(const JNode *obj, const char *key, int def)
{
    JNode *n = json_get(obj, key);
    return (n && n->type == J_BOOL) ? n->b : def;
}

int json_has(const JNode *obj, const char *key)
{
    return json_get(obj, key) != NULL;
}
