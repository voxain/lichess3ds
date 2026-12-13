#ifndef JSON_H
#define JSON_H

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;

typedef struct JNode {
    JType type;
    char *key;            /* set when the node is an object member */
    char *str;            /* J_STR */
    double num;           /* J_NUM */
    int b;                /* J_BOOL */
    struct JNode *child;  /* first element/member for J_ARR / J_OBJ */
    struct JNode *next;   /* next sibling */
} JNode;

JNode *json_parse(const char *text);
void json_free(JNode *n);

JNode *json_get(const JNode *obj, const char *key);
const char *json_str(const JNode *obj, const char *key, const char *def);
double json_num(const JNode *obj, const char *key, double def);
int json_bool(const JNode *obj, const char *key, int def);
int json_has(const JNode *obj, const char *key);

#endif
