#include <errno.h>
#include <stdint.h>
#ifndef ETIME
#define ETIME 62
#endif
#define ARG_UNUSED(x) (void)(x)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define MSEC_PER_SEC 1000
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
struct k_sem { int n; };
#define K_SEM_DEFINE(name, i, m) struct k_sem name = {i}
#define K_MSEC(x) (x)
static inline void k_sem_give(struct k_sem *s) { s->n = 1; }
static inline int k_sem_take(struct k_sem *s, int64_t t) {
  (void)t;
  if (s->n) {
    s->n = 0;
    return 0;
  }
  return -1;
}
int64_t k_uptime_get(void);
#define K_SECONDS(x) (x)
static inline int32_t k_sleep(int64_t t) { (void)t; return 0; }
