// The cold half of the owed-send rule (ws_session.h): what happens after a send was refused or failed,
// and the retry itself. Its own flash-resident file because the resident ws_session.c keeps only the
// per-send ERR_OK settle and the one `owed != 0` check per poll; this runs only after an ERR_MEM or
// once a connection has failed.
#include "ws_session/ws_session.h"

// Same as ws_session.c's fail(): idle first, so nothing is called afterwards, then the client releases
// its pcb.
static void fail_owed(ws_session_t *s, const char *reason) {
  ws_session_end(s);
  s->ops->on_close(s->ctx, reason);
}

bool ws_session_settle_refused(ws_session_t *s, uint8_t kind, err_t err, uint32_t now_us,
                               const char *reason) {
  if (err != ERR_MEM) {
    fail_owed(s, reason);
    return false;
  }
  s->owed |= kind;
  s->owed_retry_at_us = now_us + WS_SESSION_SEND_RETRY_MS * 1000u;
  return true;
}

// The lowest kind first; one that is refused again holds the later ones back, so they go out in the
// order the client owed them.
void ws_session_flush_owed(ws_session_t *s, uint32_t now_us) {
  if ((int32_t)(now_us - s->owed_retry_at_us) < 0) {
    return;
  }
  for (uint8_t kind = 1; kind != 0 && s->owed >= kind; kind = (uint8_t)(kind << 1)) {
    if ((s->owed & kind) == 0) {
      continue;
    }
    const err_t err = s->ops->resend(s->ctx, kind);
    if (s->phase == WS_PHASE_IDLE || !ws_session_settle(s, kind, err, now_us, "owed send failed") ||
        (s->owed & kind) != 0) {
      return;  // closed, or refused again
    }
  }
}
