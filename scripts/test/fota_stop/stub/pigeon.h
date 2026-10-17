/* Host stub: only what the samples' shadow.c and pigeon_fota_attempts.c use. */
#ifndef PIGEON_H
#define PIGEON_H
#include <stdbool.h>
#include <stdint.h>
#define PIGEON_FOTA_VERSION_MAX 32
#define PIGEON_FOTA_SHA256_HEX_LEN 64
struct pigeon_shadow_doc {
  int32_t target_version;
  int32_t current_version;
  const char *target_config;
  const char *current_config;
  int64_t updated_at;
};
struct pigeon_fota_info {
  char version[PIGEON_FOTA_VERSION_MAX];
  int32_t size;
  char sha256[PIGEON_FOTA_SHA256_HEX_LEN + 1];
};
enum pigeon_event { PIGEON_EVENT_CONNECTED, PIGEON_EVENT_DISCONNECTED, PIGEON_EVENT_SHADOW_UPDATE };
int pigeon_shadow_get(struct pigeon_shadow_doc *doc);
int pigeon_shadow_report(int32_t version, const char *current_config);
int pigeon_fota_confirm_boot(void);
bool pigeon_fota_update_available(const struct pigeon_fota_info *info);
int pigeon_fota_apply(const struct pigeon_fota_info *info);
bool pigeon_fota_attempt_allowed(const struct pigeon_fota_info *info,
                                 int32_t shadow_target_version);
void pigeon_fota_attempts_clear(void);
int pigeon_telemetry_flush(void);
int pigeon_telemetry_flush_now(void);
int pigeon_telemetry_set(const char *key, const char *value);
int pigeon_telemetry_record(void);
int pigeon_nidd_stop(void);
void pigeon_reboot(void);
#endif
