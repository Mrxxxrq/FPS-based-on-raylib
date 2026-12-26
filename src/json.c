/*
 * json.c —— 极简只读 JSON DOM 解析器实现（约 300 行）
 *
 * 递归下降解析：value → object / array / string / number / literal。
 * 所有节点用 malloc 分配；Json_Free 递归释放。错误时记录 error 标志并返回 NULL。
 */
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

struct JsonValue {
    JsonType type;
    double num;
    int boolean;
    char *str;
    /* array: items[0..count-1]；object: keys[0..count-1] + vals[0..count-1] */
    struct JsonValue **items;
    char **keys;
    int count;
    int cap;
};

typedef struct {
    const char *p;
    int error;
    int depth;
} Parser;

static JsonValue *NewValue(JsonType type)
{
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) v->type = type;
    return v;
}

static void SkipWs(Parser *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r') ps->p++;
}

static int HexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* 追加一个 UTF-8 码点到动态字符串 */
static int AppendUtf8(char **buf, size_t *len, size_t *cap, unsigned cp)
{
    unsigned char tmp[4];
    int n = 0;
    if (cp <= 0x7F) { tmp[n++] = (unsigned char)cp; }
    else if (cp <= 0x7FF) {
        tmp[n++] = (unsigned char)(0xC0 | (cp >> 6));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        tmp[n++] = (unsigned char)(0xE0 | (cp >> 12));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else {
        tmp[n++] = (unsigned char)(0xF0 | (cp >> 18));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    }
    if (*len + (size_t)n + 1 > *cap) {
        size_t nc = *cap ? *cap * 2 : 32;
        while (nc < *len + (size_t)n + 1) nc *= 2;
        char *nb = (char *)realloc(*buf, nc);
        if (!nb) return 0;
        *buf = nb;
        *cap = nc;
    }
    memcpy(*buf + *len, tmp, (size_t)n);
    *len += (size_t)n;
    (*buf)[*len] = '\0';
    return 1;
}

/* 读取字符串字面量，返回堆上的 UTF-8 字符串（失败返回 NULL） */
static char *ParseString(Parser *ps)
{
    if (*ps->p != '"') { ps->error = 1; return NULL; }
    ps->p++;
    size_t len = 0, cap = 32;
    char *buf = (char *)malloc(cap);
    if (!buf) { ps->error = 1; return NULL; }
    buf[0] = '\0';
    while (*ps->p && *ps->p != '"') {
        unsigned char c = (unsigned char)*ps->p++;
        if (c == '\\') {
            char e = *ps->p++;
            switch (e) {
                case '"': if (!AppendUtf8(&buf, &len, &cap, '"')) ps->error = 1; break;
                case '\\': if (!AppendUtf8(&buf, &len, &cap, '\\')) ps->error = 1; break;
                case '/': if (!AppendUtf8(&buf, &len, &cap, '/')) ps->error = 1; break;
                case 'b': if (!AppendUtf8(&buf, &len, &cap, '\b')) ps->error = 1; break;
                case 'f': if (!AppendUtf8(&buf, &len, &cap, '\f')) ps->error = 1; break;
                case 'n': if (!AppendUtf8(&buf, &len, &cap, '\n')) ps->error = 1; break;
                case 'r': if (!AppendUtf8(&buf, &len, &cap, '\r')) ps->error = 1; break;
                case 't': if (!AppendUtf8(&buf, &len, &cap, '\t')) ps->error = 1; break;
                case 'u': {
                    unsigned cp = 0;
                    for (int i = 0; i < 4; i++) {
                        int hv = HexVal(*ps->p);
                        if (hv < 0) { ps->error = 1; break; }
                        cp = cp * 16 + (unsigned)hv;
                        ps->p++;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF && ps->p[0] == '\\' && ps->p[1] == 'u') {
                        ps->p += 2;
                        unsigned lo = 0;
                        for (int i = 0; i < 4; i++) {
                            int hv = HexVal(*ps->p);
                            if (hv < 0) { ps->error = 1; break; }
                            lo = lo * 16 + (unsigned)hv;
                            ps->p++;
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    if (!AppendUtf8(&buf, &len, &cap, cp)) ps->error = 1;
                    break;
                }
                default: ps->error = 1; break;
            }
        } else {
            if (len + 2 > cap) {
                size_t nc = cap * 2;
                char *nb = (char *)realloc(buf, nc);
                if (!nb) { ps->error = 1; break; }
                buf = nb;
                cap = nc;
            }
            buf[len++] = (char)c;
            buf[len] = '\0';
        }
        if (ps->error) break;
    }
    if (*ps->p != '"') ps->error = 1;
    else ps->p++;
    if (ps->error) { free(buf); return NULL; }
    return buf;
}

static JsonValue *ParseValue(Parser *ps);

static int PushItem(JsonValue *v, char *key, JsonValue *child)
{
    if (v->count >= v->cap) {
        int nc = v->cap ? v->cap * 2 : 4;
        JsonValue **ni = (JsonValue **)realloc(v->items, sizeof(JsonValue *) * (size_t)nc);
        if (!ni) return 0;
        v->items = ni;
        if (v->type == JSON_OBJECT) {
            char **nk = (char **)realloc(v->keys, sizeof(char *) * (size_t)nc);
            if (!nk) return 0;
            v->keys = nk;
        }
        v->cap = nc;
    }
    if (v->type == JSON_OBJECT) v->keys[v->count] = key;
    v->items[v->count] = child;
    v->count++;
    return 1;
}

static JsonValue *ParseObject(Parser *ps)
{
    JsonValue *v = NewValue(JSON_OBJECT);
    if (!v) { ps->error = 1; return NULL; }
    ps->p++; /* '{' */
    SkipWs(ps);
    if (*ps->p == '}') { ps->p++; return v; }
    for (;;) {
        SkipWs(ps);
        char *key = ParseString(ps);
        if (!key || ps->error) break;
        SkipWs(ps);
        if (*ps->p != ':') { ps->error = 1; free(key); break; }
        ps->p++;
        JsonValue *child = ParseValue(ps);
        if (!child || ps->error) { free(key); break; }
        if (!PushItem(v, key, child)) { free(key); ps->error = 1; break; }
        SkipWs(ps);
        if (*ps->p == ',') { ps->p++; continue; }
        if (*ps->p == '}') { ps->p++; return v; }
        ps->error = 1;
        break;
    }
    Json_Free(v);
    return NULL;
}

static JsonValue *ParseArray(Parser *ps)
{
    JsonValue *v = NewValue(JSON_ARRAY);
    if (!v) { ps->error = 1; return NULL; }
    ps->p++; /* '[' */
    SkipWs(ps);
    if (*ps->p == ']') { ps->p++; return v; }
    for (;;) {
        JsonValue *child = ParseValue(ps);
        if (!child || ps->error) break;
        if (!PushItem(v, NULL, child)) { ps->error = 1; break; }
        SkipWs(ps);
        if (*ps->p == ',') { ps->p++; continue; }
        if (*ps->p == ']') { ps->p++; return v; }
        ps->error = 1;
        break;
    }
    Json_Free(v);
    return NULL;
}

static JsonValue *ParseNumber(Parser *ps)
{
    const char *start = ps->p;
    char *end = NULL;
    double n = strtod(start, &end);
    if (end == start) { ps->error = 1; return NULL; }
    ps->p = end;
    JsonValue *v = NewValue(JSON_NUMBER);
    if (v) v->num = n;
    return v;
}

static JsonValue *ParseValue(Parser *ps)
{
    if (++ps->depth > 64) { ps->error = 1; return NULL; }
    SkipWs(ps);
    JsonValue *v = NULL;
    char c = *ps->p;
    if (c == '{') v = ParseObject(ps);
    else if (c == '[') v = ParseArray(ps);
    else if (c == '"') {
        char *s = ParseString(ps);
        if (s) {
            v = NewValue(JSON_STRING);
            if (v) v->str = s; else free(s);
        }
    } else if (c == '-' || (c >= '0' && c <= '9')) v = ParseNumber(ps);
    else if (strncmp(ps->p, "true", 4) == 0) { ps->p += 4; v = NewValue(JSON_BOOL); if (v) v->boolean = 1; }
    else if (strncmp(ps->p, "false", 5) == 0) { ps->p += 5; v = NewValue(JSON_BOOL); if (v) v->boolean = 0; }
    else if (strncmp(ps->p, "null", 4) == 0) { ps->p += 4; v = NewValue(JSON_NULL); }
    else ps->error = 1;
    ps->depth--;
    return v;
}

JsonValue *Json_Parse(const char *text)
{
    if (!text) return NULL;
    Parser ps;
    ps.p = text;
    ps.error = 0;
    ps.depth = 0;
    JsonValue *root = ParseValue(&ps);
    if (!root || ps.error) {
        Json_Free(root);
        return NULL;
    }
    SkipWs(&ps);
    if (*ps.p != '\0') {
        Json_Free(root);
        return NULL;
    }
    return root;
}

void Json_Free(JsonValue *v)
{
    if (!v) return;
    if (v->type == JSON_STRING) free(v->str);
    if (v->type == JSON_OBJECT) {
        for (int i = 0; i < v->count; i++) free(v->keys[i]);
        free(v->keys);
    }
    if (v->type == JSON_ARRAY || v->type == JSON_OBJECT) {
        for (int i = 0; i < v->count; i++) Json_Free(v->items[i]);
        free(v->items);
    }
    free(v);
}

const JsonValue *Json_Get(const JsonValue *object, const char *key)
{
    if (!object || object->type != JSON_OBJECT) return NULL;
    for (int i = 0; i < object->count; i++) {
        if (strcmp(object->keys[i], key) == 0) return object->items[i];
    }
    return NULL;
}

const JsonValue *Json_At(const JsonValue *array, int index)
{
    if (!array || array->type != JSON_ARRAY || index < 0 || index >= array->count) return NULL;
    return array->items[index];
}

int Json_Count(const JsonValue *array)
{
    return (array && (array->type == JSON_ARRAY || array->type == JSON_OBJECT)) ? array->count : 0;
}

const char *Json_KeyAt(const JsonValue *object, int index)
{
    if (!object || object->type != JSON_OBJECT || index < 0 || index >= object->count) return NULL;
    return object->keys[index];
}

const JsonValue *Json_ValAt(const JsonValue *object, int index)
{
    if (!object || object->type != JSON_OBJECT || index < 0 || index >= object->count) return NULL;
    return object->items[index];
}

const char *Json_Str(const JsonValue *value, const char *fallback)
{
    return (value && value->type == JSON_STRING) ? value->str : fallback;
}

double Json_Num(const JsonValue *value, double fallback)
{
    return (value && value->type == JSON_NUMBER) ? value->num : fallback;
}

int Json_Bool(const JsonValue *value, int fallback)
{
    return (value && value->type == JSON_BOOL) ? value->boolean : fallback;
}

int Json_Type(const JsonValue *value)
{
    return value ? (int)value->type : (int)JSON_NULL;
}

int Json_NumArray(const JsonValue *array, float *out, int count)
{
    if (!array || array->type != JSON_ARRAY || !out) return 0;
    int n = array->count < count ? array->count : count;
    for (int i = 0; i < n; i++) {
        if (array->items[i]->type == JSON_NUMBER) out[i] = (float)array->items[i]->num;
        else n = i;
    }
    return n;
}

char *Json_ReadFile(const char *path, long *outSize)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)size + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    buf[got] = '\0';
    if (outSize) *outSize = (long)got;
    return buf;
}
