#include "nt4_number_bar.h"

#include "nt4_numeric_gauge_impl.h"

NT4NumberBar::NT4NumberBar(lv_obj_t *parent, const char *key, const char *topic, Options opts)
    : NT4NumericGauge(topic, opts.poll_rate_limit_ms, parent, key, opts.min_value, opts.max_value,
                      opts.decimals) {}

template class NT4NumericGauge<LVBarGauge>;
