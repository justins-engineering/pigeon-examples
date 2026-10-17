#include <stdint.h>
#define Z_LOG_LOCAL_DOMAIN_ID 0
#define LOG_LEVEL_NONE 0
#define CONFIG_LOG_DEFAULT_LEVEL 3
static inline uint32_t log_src_cnt_get(uint32_t domain) { (void)domain; return 0; }
static inline uint32_t log_filter_set(void *b, uint32_t d, int16_t s, uint32_t l) {
  (void)b; (void)d; (void)s; (void)l;
  return 0;
}
