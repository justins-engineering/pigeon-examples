#include <stdio.h>
void host_log(const char *lvl, const char *fmt, ...);
#define LOG_MODULE_REGISTER(...)
#define LOG_MODULE_DECLARE(...)
#define LOG_ERR(...) host_log("ERR", __VA_ARGS__)
#define LOG_WRN(...) host_log("WRN", __VA_ARGS__)
#define LOG_INF(...) host_log("INF", __VA_ARGS__)
#define LOG_DBG(...) host_log("DBG", __VA_ARGS__)
