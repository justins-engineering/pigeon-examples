/* What both host tests share: a log that keeps the last error line, and a settings store held
 * in memory, so the library's real attempt budget outlives a simulated reboot as it does on NVS.
 * Included after the sample's shadow.c. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/settings/settings.h>

#include "pigeon_fota_attempts.h"

static char last_err[256];
static int verbose;
void host_log(const char *lvl, const char *fmt, ...) {
  char line[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  if (strcmp(lvl, "ERR") == 0) {
    strcpy(last_err, line);
  }
  if (verbose) {
    printf("    [%s] %s\n", lvl, line);
  }
}

/* One key is all the budget uses. */
static char st_key[64];
static unsigned char st_val[64];
static size_t st_len;
static ssize_t st_read(void *arg, void *data, size_t len) {
  (void)arg;
  memcpy(data, st_val, len);
  return (ssize_t)len;
}
int settings_subsys_init(void) { return 0; }
int settings_name_next(const char *name, const char **next) {
  (void)name;
  if (next) {
    *next = NULL;
  }
  return 0;
}
int settings_load_subtree_direct(const char *subtree, settings_load_direct_cb cb, void *param) {
  if (st_len && strcmp(st_key, subtree) == 0) {
    return cb("", st_len, st_read, NULL, param);
  }
  return 0;
}
int settings_save_one(const char *name, const void *value, size_t len) {
  strcpy(st_key, name);
  memcpy(st_val, value, len);
  st_len = len;
  return 0;
}
int settings_delete(const char *name) {
  (void)name;
  st_len = 0;
  return 0;
}

/* The platform's shadow, and what the library's apply was asked to do. */
static struct pigeon_shadow_doc platform;
static int apply_ret;
static int apply_calls;
int pigeon_shadow_get(struct pigeon_shadow_doc *doc) {
  *doc = platform;
  return 0;
}
int pigeon_shadow_report(int32_t version, const char *c) {
  (void)c;
  (void)version;
  return 0;
}
int pigeon_fota_confirm_boot(void) { return 0; }
bool pigeon_fota_update_available(const struct pigeon_fota_info *info) {
  return strcmp(info->version, CONFIG_PIGEON_FOTA_CURRENT_VERSION) != 0;
}
/* A fresh start spends one attempt, as pigeon_fota_apply() does at byte 0; a target refused
 * before any request (-EFBIG, -EINVAL) spends none. */
int pigeon_fota_apply(const struct pigeon_fota_info *info) {
  apply_calls++;
  if (apply_ret != -EFBIG && apply_ret != -EINVAL) {
    (void)pigeon_fota_attempts_charge(info->version);
  }
  return apply_ret;
}
int pigeon_telemetry_set(const char *k, const char *v) {
  (void)k;
  (void)v;
  return 0;
}
void pigeon_reboot(void) { printf("    unexpected reboot\n"); }
int64_t k_uptime_get(void) { return 0; }
int json_obj_encode_buf(const struct json_obj_descr *d, size_t n, const void *val, char *buf,
                        size_t len) {
  (void)d;
  (void)n;
  (void)val;
  snprintf(buf, len, "{}");
  return 0;
}

/* The target is v7 naming firmware 0.2.0; the device runs 0.1.0. target_config is
 * "fw:<version>", which the json_obj_parse() stub turns into that firmware target. */
static void fresh(int err) {
  st_len = 0;
  apply_calls = 0;
  apply_ret = err;
  last_err[0] = '\0';
  platform = (struct pigeon_shadow_doc){.target_version = 7, .current_version = 6,
                                        .target_config = "fw:0.2.0", .current_config = "{}"};
}

/* The wording every stop line must carry: only a changed target_config moves target_version,
 * so a byte-identical write reopens nothing. */
#define REOPENS "until the shadow's target_config changes"

static int failed;
#define CHECK(c)                                                                                 \
  do {                                                                                           \
    if (!(c)) {                                                                                  \
      printf("    check failed (line %d): %s\n", __LINE__, #c);                                 \
      ok = 0;                                                                                    \
    }                                                                                            \
  } while (0)
#define END(name)                                                                                \
  do {                                                                                           \
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);                                               \
    failed += !ok;                                                                               \
  } while (0)
