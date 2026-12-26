/*
 * json.h —— 极简只读 JSON DOM 解析器（供关卡数据读取使用）
 *
 * 支持完整 JSON 语法：对象、数组、字符串（含 \" \\ \/ \b \f \n \r \t \uXXXX）、
 * 数字、true / false / null。解析后得到只读树，用 Json_Get / Json_At 访问。
 * 设计目标：零依赖、C99、足以读取 resources/levels/*.json 即可。
 */
#ifndef OBSIDIAN_JSON_H
#define OBSIDIAN_JSON_H

typedef enum JsonType {
    JSON_NULL = 0,
    JSON_BOOL,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT
} JsonType;

typedef struct JsonValue JsonValue;

/* 解析一段 UTF-8 JSON 文本；失败返回 NULL（不修改输入）。返回的树用 Json_Free 释放。 */
JsonValue *Json_Parse(const char *text);
void Json_Free(JsonValue *value);

/* 访问器（全部对 NULL / 类型不符安全，返回缺省值或 NULL） */
const JsonValue *Json_Get(const JsonValue *object, const char *key);
const JsonValue *Json_At(const JsonValue *array, int index);
int Json_Count(const JsonValue *array);
/* 遍历对象：第 index 个键名 / 值（用于材质字典这类键名即数据的对象） */
const char *Json_KeyAt(const JsonValue *object, int index);
const JsonValue *Json_ValAt(const JsonValue *object, int index);
const char *Json_Str(const JsonValue *value, const char *fallback);
double Json_Num(const JsonValue *value, double fallback);
int Json_Bool(const JsonValue *value, int fallback);
int Json_Type(const JsonValue *value);

/* 把 JSON 数字数组读进 float out[count]；返回实际读到的元素数。 */
int Json_NumArray(const JsonValue *array, float *out, int count);

/* 读取整个文件到以 \0 结尾的堆缓冲（调用方 free）；失败返回 NULL。 */
char *Json_ReadFile(const char *path, long *outSize);

#endif /* OBSIDIAN_JSON_H */
