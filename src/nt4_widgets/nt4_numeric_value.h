#pragma once

#include <cstdint>

#include "nt4/networktables_ws.h"
#include "nt4_widgets/nt4_bound_topic.h"

enum class NT4NumericValueType {
  kDouble,
  kInt,
};

// Preserve the wire type so integer topics keep their exact int64 value
// until a widget applies its own presentation-specific conversion.
struct NT4NumericValue {
  NT4NumericValueType type;
  union {
    double as_double;
    int64_t as_int;
  };
};

// Reads the topic as a double, else as an int: `get_double` and `get_int` are the two reads, so
// the same rule serves a bare (ref, name) pair and an NT4BoundTopic.
template <class GetDouble, class GetInt>
inline bool nt4_read_numeric_with(GetDouble get_double, GetInt get_int, NT4NumericValue *value) {
  if (value == nullptr) {
    return false;
  }

  double as_double = 0.0;
  if (get_double(&as_double)) {
    value->type = NT4NumericValueType::kDouble;
    value->as_double = as_double;
    return true;
  }

  int64_t as_int = 0;
  if (get_int(&as_int)) {
    value->type = NT4NumericValueType::kInt;
    value->as_int = as_int;
    return true;
  }

  return false;
}

inline bool nt4_read_numeric_value(nt4_topic_ref_t *ref, const char *topic,
                                   NT4NumericValue *value) {
  return nt4_read_numeric_with([&](double *d) { return nt4_get_double_ref(ref, topic, d); },
                               [&](int64_t *i) { return nt4_get_int_ref(ref, topic, i); }, value);
}

inline bool nt4_read_numeric_value(NT4BoundTopic &topic, NT4NumericValue *value) {
  return nt4_read_numeric_with([&](double *d) { return topic.get_double(d); },
                               [&](int64_t *i) { return topic.get_int(i); }, value);
}
