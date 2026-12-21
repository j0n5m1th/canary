#pragma once

// The Systemcore session: one NT4 link to one Systemcore, from the moment it opens to the moment it drops
// (nt4_session_id()). Whatever the Board learned from the Systemcore (an address, a radio reading, a
// hardware status) belongs to the session it was learned in, and is forgotten the moment that session is
// over: when the link drops, and for good when the Board comes back to the same Systemcore or, after
// Candidate rotation, to another one. A Stamp is the one way a client holds such a reading, so the rule
// is written here and not once per client.
//
// What a client keeps across a drop on purpose: the alerts table (the last snapshot stays on screen until
// the next one replaces it) and the Package alert in it (the next package check, due as soon as the link is
// back, settles it). Neither is held through a Stamp.

#include <stdint.h>

#include "nt4/networktables_ws.h"

namespace systemcore_session {

class Stamp {
public:
  // A reading was just kept: it belongs to the session that is open now. With the link down it belongs to
  // none and is not valid.
  void take() {
    id_ = nt4_session_id();
  }
  void drop() {
    id_ = 0;
  }
  // True while the session the reading was taken in is still the open one.
  bool valid() const {
    return id_ != 0 && id_ == nt4_session_id();
  }

private:
  uint32_t id_ = 0;
};

}  // namespace systemcore_session
