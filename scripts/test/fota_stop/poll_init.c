/* The FOTA budget stop of a sample that polls its shadow (wifi_init, https_init): the gate runs on
 * every unconverged poll, keyed on the poll's target_version. */
#define CONFIG_PIGEON_FOTA 1
#define CONFIG_PIGEON_SHADOW_CONFIG_MAX 320
#define CONFIG_PIGEON_FOTA_CURRENT_VERSION "0.1.0"
#include SHADOW_C
#include "host.h"

int pigeon_telemetry_flush(void) { return 0; }
int net_disconnect(void) { return 0; }
int64_t json_obj_parse(char *json, size_t len, const struct json_obj_descr *d, size_t n,
                       void *val) {
  (void)len;
  (void)d;
  (void)n;
  struct app_shadow_config *c = val;
  memset(&c->firmware, 0, sizeof(c->firmware));
  strncpy(c->firmware.version, json + 3, sizeof(c->firmware.version) - 1);
  c->firmware.size = 1000;
  return 3;
}

/* Three failed downloads at v7 spend the budget; the fourth poll is refused. */
static void spend_budget(void) {
  fresh(-EIO);
  for (int i = 0; i < 4; i++) {
    (void)shadow_sync();
  }
}

static void test_budget_stop_holds_across_identical_polls(void) {
  int ok = 1;
  spend_budget();
  CHECK(apply_calls == 3);
  (void)shadow_sync();
  (void)shadow_sync();
  CHECK(apply_calls == 3);
  END("budget_stop_holds_across_identical_polls");
}

static void test_newer_target_version_reopens_budget_stop(void) {
  int ok = 1;
  spend_budget();
  platform.target_version = 8;
  (void)shadow_sync();
  CHECK(apply_calls == 4);
  END("newer_target_version_reopens_budget_stop");
}

static void test_budget_stop_log_names_what_reopens(void) {
  int ok = 1;
  spend_budget();
  printf("    logged: %s\n", last_err);
  CHECK(strstr(last_err, "written anew") == NULL);
  CHECK(strstr(last_err, REOPENS) != NULL);
  END("budget_stop_log_names_what_reopens");
}

int main(void) {
  verbose = getenv("VERBOSE") != NULL;
  test_budget_stop_holds_across_identical_polls();
  test_newer_target_version_reopens_budget_stop();
  test_budget_stop_log_names_what_reopens();
  printf("%d failed\n", failed);
  return failed != 0;
}
