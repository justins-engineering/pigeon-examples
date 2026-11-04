#include <stddef.h>
#include <stdint.h>
struct json_obj_descr { int unused; };
#define JSON_OBJ_DESCR_PRIM(t, f, k) {0}
#define JSON_OBJ_DESCR_OBJECT(t, f, d) {0}
int64_t json_obj_parse(char *json, size_t len, const struct json_obj_descr *d, size_t n, void *val);
int json_obj_encode_buf(const struct json_obj_descr *d, size_t n, const void *val, char *buf,
                        size_t len);
