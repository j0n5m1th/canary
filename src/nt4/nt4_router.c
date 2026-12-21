#include "nt4_router.h"

static const nt4_router_t *s_router;

void nt4_router_set(const nt4_router_t *router) {
  s_router = router;
}

const nt4_router_t *nt4_router_get(void) {
  return s_router;
}
