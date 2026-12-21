// Fuzz harness: the Systemcore hub's text and binary frame parser
// (src/systemcore_diag/systemcore_diag_protocol.c, with the systemcore_diag_protocol_announce.c and
// systemcore_diag_protocol_values.c it was split into) and the FRC radio status parser
// (src/radio/radio_status_parser.c). The first input byte selects which; the rest is the payload.
// Every hub topic is announced first so a binary record reaches its decoder.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "radio_status_parser.h"
#include "systemcore_diag_protocol.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }
  const uint8_t mode = data[0] % 3u;
  const uint8_t *payload = data + 1;
  const size_t len = size - 1;

  if (mode == 2) {
    radio_status_t status;
    radio_status_parse_reset(&status);
    (void)radio_status_parse((const char *)payload, len, &status);
    (void)radio_status_usable_when_truncated(&status);
    (void)radio_status_active_band(&status);
    (void)radio_status_active_band_label(&status);

    char *text = (char *)malloc(len + 1);  // a C string for the IP helper
    if (text == NULL) {
      abort();
    }
    memcpy(text, payload, len);
    text[len] = '\0';
    char out[32];
    (void)radio_derive_ip_from_eth0(text, out, sizeof(out));
    free(text);
    return 0;
  }

  systemcore_diag_protocol_reset();
  for (int topic = 0; topic < (int)SYSDIAG_TOPIC_COUNT; ++topic) {
    if (kSystemcoreDiagTopicNames[topic] != NULL) {
      systemcore_diag_protocol_ingest_announce_name((uint32_t)topic + 1u,
                                                    kSystemcoreDiagTopicNames[topic]);
    }
  }
  if (mode == 0) {
    systemcore_diag_protocol_ingest_text_frame((const char *)payload, len);
  } else {
    systemcore_diag_protocol_ingest_binary_frame(payload, len);
  }

  // Read every stored value back: a decoder that stored something inconsistent shows up here.
  for (int topic = 0; topic < (int)SYSDIAG_TOPIC_COUNT; ++topic) {
    double d = 0;
    int64_t i = 0;
    bool b = false;
    char str[64];
    uint8_t raw[64];
    double arr[10];
    size_t n = 0;
    (void)systemcore_diag_get_double((systemcore_diag_topic_t)topic, &d);
    (void)systemcore_diag_get_int((systemcore_diag_topic_t)topic, &i);
    (void)systemcore_diag_get_bool((systemcore_diag_topic_t)topic, &b);
    (void)systemcore_diag_get_string((systemcore_diag_topic_t)topic, str, sizeof(str));
    (void)systemcore_diag_get_raw((systemcore_diag_topic_t)topic, raw, sizeof(raw), &n);
    (void)systemcore_diag_get_double_array((systemcore_diag_topic_t)topic, arr, 10, &n);
  }
  return 0;
}
