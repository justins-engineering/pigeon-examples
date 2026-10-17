/** @headerfile shadow.h */
#include "shadow.h"

#include <modem/lte_lc.h>
#include <pigeon.h>
#include <string.h>
#include <zephyr/data/json.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/printk.h>

LOG_MODULE_REGISTER(shadow);

/* The carrier asks for at most four radio accesses an hour, uplink and downlink together, so a
 * wake comes no more often than every 15 minutes. */
#define WAKE_MIN_SEC 900
/* Under CONFIG_PIGEON_TELEMETRY_BATCH_DEPTH, so no reading is dropped to make room while every
 * wake delivers. */
#define READINGS_PER_WAKE 4

/* Signalled from the library's receive thread, so a pushed shadow is applied and reported while
 * the connection it arrived on is still up. */
K_SEM_DEFINE(shadow_wakeup, 0, 1);

void shadow_event_cb(enum pigeon_event ev, const struct pigeon_shadow_doc* shadow) {
  ARG_UNUSED(shadow);

  /* A report waits for a reply that this callback's thread receives, so it is made from
   * shadow_loop()'s thread instead. */
  if (ev == PIGEON_EVENT_SHADOW_UPDATE) {
    k_sem_give(&shadow_wakeup);
  }
}

/* target_config is opaque JSON to the library; this application decides what its keys mean.
 * "firmware" decodes into the struct pigeon_fota_apply() takes. */
struct app_config {
  int telemetry_interval;
  bool reboot;
  struct pigeon_fota_info firmware;
};

static const struct json_obj_descr firmware_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct pigeon_fota_info, version, JSON_TOK_STRING_BUF),
    JSON_OBJ_DESCR_PRIM(struct pigeon_fota_info, size, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct pigeon_fota_info, sha256, JSON_TOK_STRING_BUF),
};

static const struct json_obj_descr app_config_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct app_config, telemetry_interval, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct app_config, reboot, JSON_TOK_TRUE),
    JSON_OBJ_DESCR_OBJECT(struct app_config, firmware, firmware_descr),
};

/* What a report carries: the applied interval and the firmware running, not the reboot
 * command. */
static const struct json_obj_descr report_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct app_config, telemetry_interval, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_OBJECT(struct app_config, firmware, firmware_descr),
};

/* Nothing persists across reboots: every boot applies the platform's target from here.
 * firmware is always the image running, never one being fetched. */
static struct app_config applied = {
    .telemetry_interval = 1200,
    .firmware = {.version = CONFIG_PIGEON_FOTA_CURRENT_VERSION},
};
static int32_t applied_version = -1;
/* The applied version's config asked for a reboot. */
static bool reboot_asked;
/* Reported, but not yet confirmed: reported again only at the next wake, since an event
 * already queued would otherwise start another pass at once and spend a radio access on it. */
static int32_t unconfirmed_version = -1;
/* A firmware target not yet running, and the shadow version that named it, which the attempt
 * budget is keyed on. Kept in RAM: after a reboot the reply to HELLO names it again. While it is
 * pending the shadow stays unconverged, however the fetching ended. */
static struct pigeon_fota_info pending;
static bool fota_pending;
static int32_t pending_version;
/* Not fetched again until a newer shadow is applied. */
static bool fota_stopped;
/* One update window a radio wake, so a wake stays one access. */
static bool window_done;

/* Buffered readings would be lost with the RAM holding them, and the modem is powered off
 * first so the next boot can attach at once. */
static void sample_reboot(void) {
  (void)pigeon_telemetry_flush_now();
  (void)pigeon_nidd_stop();
  (void)lte_lc_power_off();
  pigeon_reboot();
}

static int apply(const struct pigeon_shadow_doc* doc) {
  /* json_obj_parse() edits its input. */
  char buf[CONFIG_PIGEON_SHADOW_CONFIG_MAX];
  /* Keys absent from the target keep their value. reboot is a one-shot command. */
  struct app_config target = applied;

  strncpy(buf, doc->target_config, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  target.reboot = false;

  int64_t decoded =
      json_obj_parse(buf, strlen(buf), app_config_descr, ARRAY_SIZE(app_config_descr), &target);

  if (decoded < 0) {
    LOG_ERR("Shadow v%d: target_config did not parse: %lld", doc->target_version, decoded);
    return (int)decoded;
  }

  if (target.telemetry_interval < WAKE_MIN_SEC) {
    LOG_WRN(
        "Shadow v%d: telemetry_interval %d is under the carrier's 15-minute floor, using %d",
        doc->target_version, target.telemetry_interval, WAKE_MIN_SEC
    );
    target.telemetry_interval = WAKE_MIN_SEC;
  }

  /* An offered image is only applied once it runs, which a later boot reports for itself. */
  fota_pending = pigeon_fota_update_available(&target.firmware);
  fota_stopped = false;
  if (fota_pending) {
    pending = target.firmware;
    pending_version = doc->target_version;
    target.firmware = applied.firmware;
    LOG_INF(
        "Shadow v%d offers firmware %s (%d bytes)", doc->target_version, pending.version,
        pending.size
    );
  } else {
    /* Running what is offered, so a later re-offer of the same version starts a full budget. */
    pigeon_fota_attempts_clear();
  }

  applied = target;
  applied_version = doc->target_version;
  reboot_asked = target.reboot;
  LOG_INF("Applied shadow v%d: telemetry_interval=%d", applied_version, applied.telemetry_interval);

  return 0;
}

/* One update window. Must run on this thread, never the event callback's: the chunks arrive on
 * the library's receive thread. */
static void fota_window(void) {
  if (!fota_pending || fota_stopped || window_done) {
    return;
  }
  window_done = true;

  if (!pigeon_fota_attempt_allowed(&pending, pending_version)) {
    LOG_ERR(
        "FOTA: attempt budget spent for firmware %s at shadow v%d; not fetching it again until "
        "the shadow is written anew",
        pending.version, pending_version
    );
    fota_stopped = true;
    return;
  }

  int err = pigeon_fota_apply(&pending);

  if (err == 0) {
    /* A staged image is not a booted one: the image that boots reports its own version, at
     * target_version, on its first sync. */
    LOG_WRN("FOTA: firmware %s staged; rebooting into it", pending.version);
    sample_reboot();
  } else if (err == -ETIME) {
    LOG_INF("FOTA: firmware %s continues at the next wake", pending.version);
  } else if (err == -ENOENT) {
    /* Usually the target changed and the next shadow names the new one; if it did not, the
     * platform holds no such image and asking again cannot help. */
    LOG_WRN("FOTA: the platform no longer offers firmware %s", pending.version);
    fota_stopped = true;
  } else if (err == -EFBIG || err == -EINVAL) {
    /* What pigeon_fota_apply() answers before any request for a target larger than the slot or
     * malformed: every wake would refuse it again, into the log ring the LOG frames ship. */
    LOG_ERR(
        "FOTA: firmware %s cannot be applied on this device: %d; not trying again until the "
        "shadow is written anew",
        pending.version, err
    );
    fota_stopped = true;
  } else {
    LOG_WRN(
        "FOTA: firmware %s not staged: %d; trying again at the next wake", pending.version, err
    );
  }
}

int shadow_sync(void) {
  static bool confirmed;
  struct pigeon_shadow_doc doc;
  int err = pigeon_shadow_get(&doc);

  if (err) {
    LOG_WRN("No shadow yet: %d", err);
    return err;
  }

  /* The platform answered this image's HELLO, this application's definition of a healthy boot;
   * unconfirmed, MCUboot would revert a new image at the next reset. */
  if (!confirmed) {
    confirmed = pigeon_fota_confirm_boot() == 0;
  }

  if (doc.target_version > applied_version) {
    err = apply(&doc);
    if (err) {
      return err;
    }
    /* The connection that brought the target is up, so its first window goes now. */
    fota_window();
  }

  /* Converged is what this device reports, so while the target names other firmware the applied
   * config goes at the version the platform already holds. */
  int32_t report_version = fota_pending ? doc.current_version : applied_version;

  if ((!fota_pending && applied_version <= doc.current_version) ||
      applied_version == unconfirmed_version) {
    return 0;
  }

  /* Sized for the firmware object, whose sha256 alone is 64 characters. */
  char report[192];
  /* The last report the platform confirmed this boot: an unconverged one is sent only when it
   * would change what the platform shows, since each costs a billable frame. */
  static char confirmed_report[sizeof(report)];

  err = json_obj_encode_buf(
      report_descr, ARRAY_SIZE(report_descr), &applied, report, sizeof(report)
  );
  if (err) {
    LOG_ERR("Shadow v%d report did not encode: %d", applied_version, err);
    return 0;
  }
  if (fota_pending && strcmp(report, confirmed_report) == 0) {
    return 0;
  }
  err = pigeon_shadow_report(report_version, report);

  if (err == -ETIMEDOUT) {
    unconfirmed_version = applied_version;
    LOG_WRN("Shadow v%d report unconfirmed: reporting again at the next wake", report_version);
    return 0;
  }
  if (err) {
    LOG_WRN("Shadow v%d report failed: %d", report_version, err);
    return 0;
  }

  strcpy(confirmed_report, report);
  if (fota_pending) {
    LOG_INF(
        "Reported shadow v%d, short of v%d until firmware %s runs", report_version,
        applied_version, pending.version
    );
    /* A reboot command waits too: convergence is the only record that it ran. */
    return 0;
  }
  LOG_INF("Reported shadow v%d", applied_version);

  /* Only after the platform confirmed this version: the next boot then finds it converged and
   * does not reboot again, and an unconfirmed report cannot turn into a reboot loop. */
  if (reboot_asked) {
    LOG_WRN("Shadow v%d requested a reboot", applied_version);
    sample_reboot();
  }

  return 0;
}

static void take_reading(void) {
  /* Counts from 1 at every boot, so a gap in the series shows which reading was lost. */
  static unsigned int reading;
  char buf[21];

  snprintk(buf, sizeof(buf), "%lld", (long long)(k_uptime_get() / MSEC_PER_SEC));

  int err = pigeon_telemetry_set("uptime_s", buf);

  snprintk(buf, sizeof(buf), "%u", ++reading);
  if (!err) {
    err = pigeon_telemetry_set("reading", buf);
  }
  if (!err) {
    err = pigeon_telemetry_record();
  }
  if (err) {
    LOG_WRN("Reading %u not recorded: %d", reading, err);
  }
}

void shadow_loop(void) {
  int taken = 0;

  /* The reply to HELLO carries the target, so this first pass costs no access of its own. */
  (void)shadow_sync();

  /* HELLO was this hour's first radio access, so the first wake is a full interval after it. */
  int64_t next_ms =
      k_uptime_get() + (int64_t)applied.telemetry_interval * MSEC_PER_SEC / READINGS_PER_WAKE;

  while (1) {
    int64_t now = k_uptime_get();

    if (now < next_ms) {
      if (k_sem_take(&shadow_wakeup, K_MSEC(next_ms - now)) == 0) {
        (void)shadow_sync();
      }
      continue;
    }

    take_reading();
    next_ms += (int64_t)applied.telemetry_interval * MSEC_PER_SEC / READINGS_PER_WAKE;

    if (++taken < READINGS_PER_WAKE) {
      continue;
    }

    /* The wake: one frame carries the four readings, and anything the platform owes this
     * device comes back on the connection that frame opened. An update window goes first, so
     * the readings ride the connection its requests keep up. */
    taken = 0;
    unconfirmed_version = -1;
    window_done = false;
    fota_window();

    int err = pigeon_telemetry_flush_now();

    if (err) {
      LOG_WRN("Telemetry not sent: %d (the readings stay buffered)", err);
    }
    (void)shadow_sync();
  }
}
