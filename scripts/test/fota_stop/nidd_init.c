/* nidd_init's FOTA stop and reopen decisions. shadow.c is included whole so its statics can be
 * reset to simulate a reboot. */
#define CONFIG_PIGEON_SHADOW_CONFIG_MAX 320
#define CONFIG_PIGEON_FOTA_CURRENT_VERSION "0.1.0"
#include SHADOW_C
#include "host.h"

int pigeon_telemetry_flush_now(void) { return 0; }
int pigeon_telemetry_record(void) { return 0; }
int pigeon_nidd_stop(void) { return 0; }
int lte_lc_power_off(void) { return 0; }
int64_t json_obj_parse(char *json, size_t len, const struct json_obj_descr *d, size_t n,
                       void *val) {
  (void)len;
  (void)d;
  (void)n;
  struct app_config *c = val;
  memset(&c->firmware, 0, sizeof(c->firmware));
  strncpy(c->firmware.version, json + 3, sizeof(c->firmware.version) - 1);
  c->firmware.size = 1000;
  return 3;
}

/* What shadow_loop() does at a boot and at a wake. */
static void boot(void) {
  applied = (struct app_config){
      .telemetry_interval = 1200, .firmware = {.version = CONFIG_PIGEON_FOTA_CURRENT_VERSION}};
  applied_version = -1;
  reboot_asked = false;
  unconfirmed_version = -1;
  memset(&pending, 0, sizeof(pending));
  fota_pending = false;
  pending_version = 0;
  fota_stopped = false;
  window_done = false;
  (void)shadow_sync();
}
static void wake(void) {
  unconfirmed_version = -1;
  window_done = false;
  fota_window();
  (void)shadow_sync();
}
/* The platform pushes or re-sends its shadow (the event path). */
static void deliver(int32_t version, const char *config) {
  platform.target_version = version;
  platform.target_config = config;
  (void)shadow_sync();
}

/* Three charged windows at v7, then the budget stops it. */
static void spend_budget(void) {
  fresh(-EIO);
  boot();
  wake();
  wake();
  wake();
}

static void test_budget_stop_holds_across_identical_resend(void) {
  int ok = 1;
  spend_budget();
  CHECK(fota_stopped);
  CHECK(apply_calls == 3);
  deliver(7, "fw:0.2.0");
  wake();
  wake();
  CHECK(apply_calls == 3);
  END("budget_stop_holds_across_identical_resend");
}

static void test_budget_stop_holds_across_reboot(void) {
  int ok = 1;
  spend_budget();
  boot();
  wake();
  CHECK(apply_calls == 3);
  CHECK(fota_stopped);
  END("budget_stop_holds_across_reboot");
}

static void test_newer_target_version_reopens_budget_stop(void) {
  int ok = 1;
  spend_budget();
  deliver(8, "fw:0.2.0");
  /* This wake already had its window. */
  CHECK(apply_calls == 3);
  wake();
  CHECK(apply_calls == 4);
  CHECK(!fota_stopped);
  END("newer_target_version_reopens_budget_stop");
}

static void test_fota_none_stop_reopens_at_reboot(void) {
  int ok = 1;
  fresh(-ENOENT);
  boot();
  wake();
  deliver(7, "fw:0.2.0");
  wake();
  CHECK(apply_calls == 1);
  boot();
  CHECK(apply_calls == 2);
  END("fota_none_stop_reopens_at_reboot");
}

static void test_budget_stop_log_names_what_reopens(void) {
  int ok = 1;
  spend_budget();
  printf("    logged: %s\n", last_err);
  CHECK(strstr(last_err, "written anew") == NULL);
  CHECK(strstr(last_err, REOPENS) != NULL);
  END("budget_stop_log_names_what_reopens");
}

static void test_unappliable_stop_log_names_what_reopens(void) {
  int ok = 1;
  fresh(-EFBIG);
  boot();
  printf("    logged: %s\n", last_err);
  CHECK(strstr(last_err, "written anew") == NULL);
  CHECK(strstr(last_err, REOPENS) != NULL);
  END("unappliable_stop_log_names_what_reopens");
}

int main(void) {
  verbose = getenv("VERBOSE") != NULL;
  test_budget_stop_holds_across_identical_resend();
  test_budget_stop_holds_across_reboot();
  test_newer_target_version_reopens_budget_stop();
  test_fota_none_stop_reopens_at_reboot();
  test_budget_stop_log_names_what_reopens();
  test_unappliable_stop_log_names_what_reopens();
  printf("%d failed\n", failed);
  return failed != 0;
}
