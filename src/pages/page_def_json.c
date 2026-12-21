#include "page_def_json.h"

#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// Hand-written recursive-descent parser specialized to the page schema (see the
// header). Unknown keys are errors, so no value is ever skipped: every value is
// parsed as the type its member requires. The recursion is the document's fixed
// depth (root, widgets, one widget, one layout block, one array), never more.

// --- names -----------------------------------------------------------------------------

// The `type` strings, indexed by page_def_kind_t (the list is page_kinds.def).
static const char *const kKindNames[PAGE_DEF_KIND_COUNT] = {
#define PAGE_KIND(id, name, ...) name,
#include "page_kinds.def"
#undef PAGE_KIND
};

// A preset's label when the widget gives none (NULL for every other kind), in kind order.
static const char *const kDefaultLabels[PAGE_DEF_KIND_COUNT] = {
#define PAGE_KIND(id, name, label, ...) label,
#include "page_kinds.def"
#undef PAGE_KIND
};

const char *page_def_kind_default_label(page_def_kind_t kind) {
  return (unsigned)kind < (unsigned)PAGE_DEF_KIND_COUNT ? kDefaultLabels[kind] : NULL;
}

// Widget kinds the board has but a custom page may not use.
static const char *const kBuiltinOnlyKinds[] = {
    "local_text",     "controlword_bool",   "double_key_value",      "auto_selectable",
    "alerts_list",    "chassis_velocities", "swerve_chassis",        "field_map",
    "bandwidth_view", "connection_splash",  "safe_area_calibration", "camera_stream",
};

static const char *const kErrorNames[PAGE_DEF_ERR_COUNT] = {
    "ok",
    "too_large",
    "syntax",
    "bad_string",
    "wrong_type",
    "unknown_key",
    "duplicate_key",
    "missing",
    "forbidden",
    "not_integer",
    "out_of_range",
    "bad_length",
    "bad_value",
    "unsupported_version",
    "unknown_kind",
    "builtin_only",
    "bad_topic",
    "bad_span",
    "off_grid",
    "overlap",
    "bad_range",
    "bad_key",
};

const char *page_def_kind_name(page_def_kind_t kind) {
  if ((unsigned)kind >= (unsigned)PAGE_DEF_KIND_COUNT) {
    return NULL;
  }
  return kKindNames[kind];
}

const char *page_def_error_code_name(page_def_error_code_t code) {
  if ((unsigned)code >= (unsigned)PAGE_DEF_ERR_COUNT) {
    return NULL;
  }
  return kErrorNames[code];
}

// --- members and the per-kind field table ------------------------------------------------

enum {
  ROOT_VERSION,
  ROOT_ORDER,
  ROOT_HIDDEN,
  ROOT_LANDSCAPE,
  ROOT_PORTRAIT,
  ROOT_WIDGETS,
  ROOT_COUNT
};
static const char *const kRootKeys[ROOT_COUNT] = {"version",   "order",    "hidden",
                                                  "landscape", "portrait", "widgets"};

enum {
  W_TYPE,
  W_TOPIC,
  W_LABEL,
  W_MIN,
  W_MAX,
  W_DECIMALS,
  W_UNIT,
  W_INVERT,
  W_LANDSCAPE,
  W_PORTRAIT,
  W_COUNT
};
static const char *const kWidgetKeys[W_COUNT] = {
    "type", "topic", "label", "min", "max", "decimals", "unit", "invert", "landscape", "portrait"};

#define BIT(i) ((uint16_t)(1u << (i)))
// The names page_kinds.def's `required` and `optional` columns are written in.
#define FIELD_TOPIC BIT(W_TOPIC)
#define FIELD_LABEL BIT(W_LABEL)
#define FIELD_MIN BIT(W_MIN)
#define FIELD_MAX BIT(W_MAX)
#define FIELD_DECIMALS BIT(W_DECIMALS)
#define FIELD_UNIT BIT(W_UNIT)
#define FIELD_INVERT BIT(W_INVERT)
#define FIELDS_NONE 0
#define FIELDS_TOPIC_LABEL (FIELD_TOPIC | FIELD_LABEL)
#define FIELDS_RANGE (FIELDS_TOPIC_LABEL | FIELD_MIN | FIELD_MAX | FIELD_DECIMALS)

// Fields each kind must have / may have (bit = member index above); anything else
// is forbidden. The kinds in enum order (page_kinds.def).
static const uint16_t kRequired[PAGE_DEF_KIND_COUNT] = {
#define PAGE_KIND(id, name, label, required, ...) required,
#include "page_kinds.def"
#undef PAGE_KIND
};
static const uint16_t kOptional[PAGE_DEF_KIND_COUNT] = {
#define PAGE_KIND(id, name, label, required, optional, ...) optional,
#include "page_kinds.def"
#undef PAGE_KIND
};

int page_def_kind_member_use(page_def_kind_t kind, const char *member) {
  if ((unsigned)kind >= (unsigned)PAGE_DEF_KIND_COUNT || member == NULL) {
    return 0;
  }
  for (unsigned f = W_TOPIC; f <= W_INVERT; ++f) {
    if (strcmp(member, kWidgetKeys[f]) == 0) {
      return (kRequired[kind] & BIT(f)) ? 2 : ((kOptional[kind] & BIT(f)) ? 1 : 0);
    }
  }
  return 0;
}

static bool kind_has_range(page_def_kind_t k) {
  return k == PAGE_DEF_KIND_NUMBER_BAR || k == PAGE_DEF_KIND_RADIAL_GAUGE ||
         k == PAGE_DEF_KIND_NUMBER_SLIDER;
}

// --- parser state ----------------------------------------------------------------------

typedef struct {
  const char *s;
  size_t len;
  size_t pos;
  page_def_t *out;
  page_def_error_t *err;
  char path[PAGE_DEF_ERROR_PATH_MAX];  // where the parser is now, maintained as it descends
  size_t path_len;
  bool same;              // the page's `portrait` is "same"
  uint16_t has_portrait;  // bit i: widget i has a `portrait` block (PAGE_DEF_MAX_WIDGETS bits)
} ps_t;

// --- errors and the current path ------------------------------------------------------------

static bool fail(ps_t *p, page_def_error_code_t code, const char *fmt, ...) {
  p->err->code = code;
  memcpy(p->err->path, p->path, p->path_len + 1);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(p->err->detail, sizeof(p->err->detail), fmt, ap);
  va_end(ap);
  return false;
}

static bool syntax(ps_t *p, const char *what) {
  return fail(p, PAGE_DEF_ERR_SYNTAX, "at byte %lu: %s", (unsigned long)p->pos, what);
}

static bool bad_string(ps_t *p, const char *what) {
  return fail(p, PAGE_DEF_ERR_BAD_STRING, "at byte %lu: %s", (unsigned long)p->pos, what);
}

// Replaces the whole path (used by the checks that run after a widget or the document).
static void path_set(ps_t *p, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(p->path, sizeof(p->path), fmt, ap);
  va_end(ap);
  p->path_len = strlen(p->path);
}

// Appends text (whole UTF-8 characters only, so a cut never splits one) as a member
// (with a "." before it unless the path is empty) or, with dot false, as an "[n]".
static void path_append(ps_t *p, const char *text, bool dot) {
  size_t n = p->path_len;
  const size_t max = PAGE_DEF_ERROR_PATH_MAX - 1;
  if (dot && n > 0 && n < max) {
    p->path[n++] = '.';
  }
  for (const unsigned char *c = (const unsigned char *)text; *c;) {
    size_t k = *c >= 0xF0 ? 4 : *c >= 0xE0 ? 3 : *c >= 0xC0 ? 2 : 1;
    if (n + k > max) {
      break;
    }
    memcpy(p->path + n, c, k);
    n += k;
    c += k;
  }
  p->path[n] = '\0';
  p->path_len = n;
}

static void path_pop(ps_t *p, size_t saved) {
  p->path_len = saved;
  p->path[saved] = '\0';
}

static void path_index(ps_t *p, unsigned i) {
  char b[12];
  snprintf(b, sizeof(b), "[%u]", i);
  path_append(p, b, false);
}

// --- scanning --------------------------------------------------------------------------

static void skip_ws(ps_t *p) {
  while (p->pos < p->len) {
    char c = p->s[p->pos];
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
      break;
    }
    ++p->pos;
  }
}

static int peek(const ps_t *p) {
  return p->pos < p->len ? (unsigned char)p->s[p->pos] : -1;
}

static bool is_digit(int c) {
  return c >= '0' && c <= '9';
}

static bool is_value_start(int c) {
  return c == '{' || c == '[' || c == '"' || c == '-' || is_digit(c) || c == 't' || c == 'f' ||
         c == 'n';
}

// The value here is not the type its member needs: a type error if it is some valid
// JSON value, a syntax error if it is not even the start of one.
static bool mismatch(ps_t *p, const char *expected) {
  int c = peek(p);
  if (!is_value_start(c)) {
    return syntax(p, "expected a value");
  }
  if (c == 't' || c == 'f' || c == 'n') {
    // A literal must be a whole one ("tru" is malformed JSON, not a wrong type).
    const char *word = c == 't' ? "true" : c == 'f' ? "false" : "null";
    size_t n = strlen(word);
    if (p->len - p->pos < n || memcmp(p->s + p->pos, word, n) != 0) {
      return syntax(p, "bad literal");
    }
  }
  return fail(p, PAGE_DEF_ERR_WRONG_TYPE, "%s", expected);
}

// --- strings ---------------------------------------------------------------------------

// A string being decoded: up to cap bytes are kept (buf has room for the NUL), total
// counts every byte the full string has, over says some did not fit. A character is
// kept whole or not at all.
typedef struct {
  char *buf;
  size_t cap;
  size_t len;
  size_t total;
  bool over;
} sbuf_t;

static void sb_put(sbuf_t *b, uint32_t cp) {
  char t[4];
  size_t n;
  if (cp < 0x80) {
    t[0] = (char)cp;
    n = 1;
  } else if (cp < 0x800) {
    t[0] = (char)(0xC0 | (cp >> 6));
    t[1] = (char)(0x80 | (cp & 0x3F));
    n = 2;
  } else if (cp < 0x10000) {
    t[0] = (char)(0xE0 | (cp >> 12));
    t[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    t[2] = (char)(0x80 | (cp & 0x3F));
    n = 3;
  } else {
    t[0] = (char)(0xF0 | (cp >> 18));
    t[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    t[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    t[3] = (char)(0x80 | (cp & 0x3F));
    n = 4;
  }
  b->total += n;
  if (!b->over && b->len + n <= b->cap) {
    memcpy(b->buf + b->len, t, n);
    b->len += n;
  } else {
    b->over = true;
  }
}

// Decodes one UTF-8 sequence from s[0, avail): its length, or 0 when invalid (a bad
// lead or continuation byte, an overlong form, an encoded surrogate, above U+10FFFF,
// or cut short).
static size_t utf8_decode(const unsigned char *s, size_t avail, uint32_t *cp) {
  unsigned c = s[0];
  if (c < 0x80) {
    *cp = c;
    return 1;
  }
  if (c < 0xC2) {
    return 0;
  }
  size_t n = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
  if (c >= 0xF5 || avail < n) {
    return 0;
  }
  for (size_t i = 1; i < n; ++i) {
    if ((s[i] & 0xC0) != 0x80) {
      return 0;
    }
  }
  uint32_t v;
  if (n == 2) {
    v = ((c & 0x1Fu) << 6) | (s[1] & 0x3Fu);
  } else if (n == 3) {
    v = ((c & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
    if (v < 0x800 || (v >= 0xD800 && v <= 0xDFFF)) {
      return 0;
    }
  } else {
    v = ((c & 0x07u) << 18) | ((s[1] & 0x3Fu) << 12) | ((s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu);
    if (v < 0x10000 || v > 0x10FFFF) {
      return 0;
    }
  }
  *cp = v;
  return n;
}

// Four hex digits at s (the caller checked there are four bytes).
static bool hex4(const char *s, uint32_t *v) {
  uint32_t r = 0;
  for (int i = 0; i < 4; ++i) {
    char c = s[i];
    uint32_t d;
    if (c >= '0' && c <= '9') {
      d = (uint32_t)(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      d = (uint32_t)(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      d = (uint32_t)(c - 'A' + 10);
    } else {
      return false;
    }
    r = (r << 4) | d;
  }
  *v = r;
  return true;
}

// Parses the string at p->pos (an opening quote) into b. A decoded character below
// 0x20 is an error however it was written (raw, \n, \u0001, ...).
static bool parse_string(ps_t *p, sbuf_t *b) {
  b->len = 0;
  b->total = 0;
  b->over = false;
  ++p->pos;
  for (;;) {
    if (p->pos >= p->len) {
      return syntax(p, "unterminated string");
    }
    unsigned c = (unsigned char)p->s[p->pos];
    if (c == '"') {
      ++p->pos;
      break;
    }
    if (c < 0x20) {
      return bad_string(p, "control character");
    }
    if (c == '\\') {
      ++p->pos;
      if (p->pos >= p->len) {
        return syntax(p, "unterminated string");
      }
      char e = p->s[p->pos];
      uint32_t cp = 0;
      switch (e) {
        case '"':
        case '\\':
        case '/':
          cp = (uint32_t)(unsigned char)e;
          ++p->pos;
          break;
        case 'b':
        case 'f':
        case 'n':
        case 'r':
        case 't':
          return bad_string(p, "control character");
        case 'u': {
          if (p->len - p->pos < 5 || !hex4(p->s + p->pos + 1, &cp)) {
            return bad_string(p, "bad \\u escape");
          }
          p->pos += 5;
          if (cp < 0x20) {
            return bad_string(p, "control character");
          }
          if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return bad_string(p, "lone surrogate");
          }
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            uint32_t lo = 0;
            if (p->len - p->pos < 6 || p->s[p->pos] != '\\' || p->s[p->pos + 1] != 'u' ||
                !hex4(p->s + p->pos + 2, &lo) || lo < 0xDC00 || lo > 0xDFFF) {
              return bad_string(p, "lone surrogate");
            }
            p->pos += 6;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          }
          sb_put(b, cp);
          continue;
        }
        default:
          return bad_string(p, "bad escape");
      }
      sb_put(b, cp);
    } else if (c < 0x80) {
      sb_put(b, c);
      ++p->pos;
    } else {
      uint32_t cp;
      size_t n = utf8_decode((const unsigned char *)p->s + p->pos, p->len - p->pos, &cp);
      if (n == 0) {
        return bad_string(p, "invalid UTF-8");
      }
      sb_put(b, cp);
      p->pos += n;
    }
  }
  b->buf[b->len] = '\0';
  return true;
}

// A member value that must be a string.
static bool parse_str_value(ps_t *p, sbuf_t *b) {
  if (peek(p) != '"') {
    return mismatch(p, "expected a string");
  }
  return parse_string(p, b);
}

// --- numbers ---------------------------------------------------------------------------

typedef struct {
  bool neg;
  bool is_int;   // no fraction and no exponent
  uint32_t mag;  // integer magnitude, saturated at INT32_MAX
  uint64_t sig;  // significant digits (up to ~19), value = sig * 10^exp10
  int exp10;
} num_t;

#define INT_SATURATE 2147483647u

// Scans a JSON number at p->pos (a '-' or a digit), strict RFC 8259 grammar.
static bool scan_number(ps_t *p, num_t *n) {
  const char *s = p->s;
  size_t i = p->pos;
  const size_t len = p->len;
  const uint64_t sig_limit = (UINT64_MAX - 9) / 10;
  n->neg = false;
  n->is_int = true;
  n->mag = 0;
  n->sig = 0;
  n->exp10 = 0;
  if (s[i] == '-') {
    n->neg = true;
    ++i;
  }
  if (i >= len || !is_digit((unsigned char)s[i])) {
    p->pos = i;
    return syntax(p, "bad number");
  }
  if (s[i] == '0') {
    ++i;
    if (i < len && is_digit((unsigned char)s[i])) {
      p->pos = i;
      return syntax(p, "leading zero in number");
    }
  } else {
    while (i < len && is_digit((unsigned char)s[i])) {
      uint32_t d = (uint32_t)(s[i] - '0');
      n->mag = n->mag > (INT_SATURATE - d) / 10 ? INT_SATURATE : n->mag * 10 + d;
      if (n->sig <= sig_limit) {
        n->sig = n->sig * 10 + d;
      } else {
        ++n->exp10;
      }
      ++i;
    }
  }
  if (i < len && s[i] == '.') {
    n->is_int = false;
    ++i;
    if (i >= len || !is_digit((unsigned char)s[i])) {
      p->pos = i;
      return syntax(p, "bad number");
    }
    while (i < len && is_digit((unsigned char)s[i])) {
      if (n->sig <= sig_limit) {
        n->sig = n->sig * 10 + (uint64_t)(s[i] - '0');
        --n->exp10;
      }
      ++i;
    }
  }
  if (i < len && (s[i] == 'e' || s[i] == 'E')) {
    n->is_int = false;
    ++i;
    bool eneg = false;
    if (i < len && (s[i] == '+' || s[i] == '-')) {
      eneg = s[i] == '-';
      ++i;
    }
    if (i >= len || !is_digit((unsigned char)s[i])) {
      p->pos = i;
      return syntax(p, "bad number");
    }
    int e = 0;
    while (i < len && is_digit((unsigned char)s[i])) {
      if (e < 100000) {
        e = e * 10 + (s[i] - '0');
      }
      ++i;
    }
    n->exp10 += eneg ? -e : e;
  }
  p->pos = i;
  return true;
}

static double pow10_int(int e) {
  double r = 1.0;
  double b = 10.0;
  while (e > 0) {
    if (e & 1) {
      r *= b;
    }
    b *= b;  // may overflow to infinity: that is the answer for a huge exponent
    e >>= 1;
  }
  return r;
}

static double num_to_double(const num_t *n) {
  if (n->sig == 0) {
    return 0.0;
  }
  double v = (double)n->sig;
  if (n->exp10 > 0) {
    v *= pow10_int(n->exp10);
  } else if (n->exp10 < 0) {
    v /= pow10_int(-n->exp10);
  }
  return n->neg ? -v : v;
}

static bool is_finite_double(double v) {
  return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static bool parse_int(ps_t *p, long lo, long hi, long *val) {
  int c = peek(p);
  if (c != '-' && !is_digit(c)) {
    return mismatch(p, "expected an integer");
  }
  num_t n;
  if (!scan_number(p, &n)) {
    return false;
  }
  if (!n.is_int) {
    return fail(p, PAGE_DEF_ERR_NOT_INTEGER, "must be an integer");
  }
  long v = n.neg ? -(long)n.mag : (long)n.mag;
  if (v < lo || v > hi) {
    return fail(p, PAGE_DEF_ERR_OUT_OF_RANGE, "%ld is out of range %ld..%ld", v, lo, hi);
  }
  *val = v;
  return true;
}

static bool parse_double(ps_t *p, double *val) {
  int c = peek(p);
  if (c != '-' && !is_digit(c)) {
    return mismatch(p, "expected a number");
  }
  num_t n;
  if (!scan_number(p, &n)) {
    return false;
  }
  *val = num_to_double(&n);
  return true;
}

static bool parse_bool(ps_t *p, bool *val) {
  int c = peek(p);
  if (c != 't' && c != 'f') {
    return mismatch(p, "expected true or false");
  }
  const char *word = c == 't' ? "true" : "false";
  size_t n = strlen(word);
  if (p->len - p->pos < n || memcmp(p->s + p->pos, word, n) != 0) {
    return syntax(p, "bad literal");
  }
  p->pos += n;
  *val = c == 't';
  return true;
}

// An array of exactly two integers, each in lo..hi, at the current path.
static bool parse_int_pair(ps_t *p, long lo, long hi, long v[2]) {
  if (peek(p) != '[') {
    return mismatch(p, "expected an array");
  }
  ++p->pos;
  skip_ws(p);
  if (peek(p) == ']') {
    return fail(p, PAGE_DEF_ERR_BAD_LENGTH, "expected 2 elements");
  }
  unsigned count = 0;
  for (;;) {
    if (count == 2) {
      if (!is_value_start(peek(p))) {
        return syntax(p, "expected a value");
      }
      return fail(p, PAGE_DEF_ERR_BAD_LENGTH, "expected 2 elements");
    }
    size_t base = p->path_len;
    path_index(p, count);
    if (!parse_int(p, lo, hi, &v[count])) {
      return false;
    }
    path_pop(p, base);
    ++count;
    skip_ws(p);
    int c = peek(p);
    if (c == ',') {
      ++p->pos;
      skip_ws(p);
      continue;
    }
    if (c == ']') {
      ++p->pos;
      if (count != 2) {
        return fail(p, PAGE_DEF_ERR_BAD_LENGTH, "expected 2 elements");
      }
      return true;
    }
    return syntax(p, "expected ',' or ']'");
  }
}

// --- objects ---------------------------------------------------------------------------

typedef bool (*member_fn)(ps_t *p, unsigned idx, void *user);

// Reads a member name, rejects unknown and repeated ones, and leaves the name on the
// path (the caller pops it once the value is parsed).
static bool read_key(ps_t *p, const char *const *names, unsigned n, uint32_t *seen, unsigned *idx) {
  char kb[24];
  sbuf_t sb = {kb, sizeof(kb) - 1, 0, 0, false};
  if (peek(p) != '"') {
    return syntax(p, "expected a member name");
  }
  if (!parse_string(p, &sb)) {
    return false;
  }
  unsigned i = 0;
  while (i < n && (sb.over || strcmp(kb, names[i]) != 0)) {
    ++i;
  }
  if (i == n) {
    path_append(p, kb, true);
    return fail(p, PAGE_DEF_ERR_UNKNOWN_KEY, "unknown key");
  }
  path_append(p, names[i], true);
  if (*seen & (1u << i)) {
    return fail(p, PAGE_DEF_ERR_DUPLICATE_KEY, "duplicate key");
  }
  *seen |= 1u << i;
  *idx = i;
  return true;
}

// Parses the object at p->pos, handing each member's value to fn. *seen gets a bit per
// member name that appeared.
static bool parse_object(ps_t *p, const char *const *names, unsigned n, uint32_t *seen,
                         member_fn fn, void *user) {
  *seen = 0;
  if (peek(p) != '{') {
    return mismatch(p, "expected an object");
  }
  ++p->pos;
  skip_ws(p);
  if (peek(p) == '}') {
    ++p->pos;
    return true;
  }
  for (;;) {
    size_t base = p->path_len;
    unsigned idx = 0;
    if (!read_key(p, names, n, seen, &idx)) {
      return false;
    }
    skip_ws(p);
    if (peek(p) != ':') {
      return syntax(p, "expected ':'");
    }
    ++p->pos;
    skip_ws(p);
    if (!fn(p, idx, user)) {
      return false;
    }
    path_pop(p, base);
    skip_ws(p);
    int c = peek(p);
    if (c == ',') {
      ++p->pos;
      skip_ws(p);
      continue;
    }
    if (c == '}') {
      ++p->pos;
      return true;
    }
    return syntax(p, "expected ',' or '}'");
  }
}

// `"required"` for a member the object lacks.
static bool missing_member(ps_t *p, const char *name, const char *detail) {
  path_append(p, name, true);
  return fail(p, PAGE_DEF_ERR_MISSING, "%s", detail);
}

// --- a page layout block: {"grid": [cols, rows]} -----------------------------------------------

static bool grid_member(ps_t *p, unsigned idx, void *user) {
  (void)idx;
  uint8_t *dims = (uint8_t *)user;
  long v[2];
  if (!parse_int_pair(p, 1, PAGE_DEF_GRID_MAX, v)) {
    return false;
  }
  dims[0] = (uint8_t)v[0];
  dims[1] = (uint8_t)v[1];
  return true;
}

static bool parse_grid_block(ps_t *p, uint8_t *cols, uint8_t *rows) {
  static const char *const keys[] = {"grid"};
  uint8_t dims[2] = {0, 0};
  uint32_t seen;
  if (!parse_object(p, keys, 1, &seen, grid_member, dims)) {
    return false;
  }
  if (!(seen & 1u)) {
    return missing_member(p, "grid", "required");
  }
  *cols = dims[0];
  *rows = dims[1];
  return true;
}

// --- a widget layout block: {"at": [col, row], "size": [cols, rows]} ---------------------------

static bool cell_member(ps_t *p, unsigned idx, void *user) {
  page_def_cell_t *cell = (page_def_cell_t *)user;
  long v[2];
  if (idx == 0) {
    if (!parse_int_pair(p, 0, PAGE_DEF_GRID_MAX - 1, v)) {
      return false;
    }
    cell->col = (uint8_t)v[0];
    cell->row = (uint8_t)v[1];
  } else {
    if (!parse_int_pair(p, 1, PAGE_DEF_GRID_MAX, v)) {
      return false;
    }
    cell->col_span = (uint8_t)v[0];
    cell->row_span = (uint8_t)v[1];
  }
  return true;
}

static bool parse_cell_block(ps_t *p, page_def_cell_t *cell) {
  static const char *const keys[] = {"at", "size"};
  uint32_t seen;
  if (!parse_object(p, keys, 2, &seen, cell_member, cell)) {
    return false;
  }
  if (!(seen & 1u)) {
    return missing_member(p, "at", "required");
  }
  if (!(seen & 2u)) {
    return missing_member(p, "size", "required");
  }
  return true;
}

// --- widgets ---------------------------------------------------------------------------

typedef struct {
  page_def_widget_t *w;
  unsigned index;
} widget_ctx_t;

// Length rule for a decoded string: 1..max bytes.
static bool check_text_length(ps_t *p, const sbuf_t *sb, size_t max) {
  if (sb->total == 0) {
    return fail(p, PAGE_DEF_ERR_BAD_LENGTH, "empty, at least 1 byte");
  }
  if (sb->total > max) {
    return fail(p, PAGE_DEF_ERR_BAD_LENGTH, "%lu bytes, at most %lu", (unsigned long)sb->total,
                (unsigned long)max);
  }
  return true;
}

static bool parse_text_member(ps_t *p, char *dest, size_t max) {
  sbuf_t sb = {dest, max, 0, 0, false};
  if (!parse_str_value(p, &sb)) {
    return false;
  }
  return check_text_length(p, &sb, max);
}

static bool parse_type_member(ps_t *p, widget_ctx_t *wc) {
  char tb[24];
  sbuf_t sb = {tb, sizeof(tb) - 1, 0, 0, false};
  if (!parse_str_value(p, &sb)) {
    return false;
  }
  if (!sb.over) {
    for (int k = 0; k < PAGE_DEF_KIND_COUNT; ++k) {
      if (strcmp(tb, kKindNames[k]) == 0) {
        wc->w->kind = (page_def_kind_t)k;
        return true;
      }
    }
    for (size_t k = 0; k < sizeof(kBuiltinOnlyKinds) / sizeof(kBuiltinOnlyKinds[0]); ++k) {
      if (strcmp(tb, kBuiltinOnlyKinds[k]) == 0) {
        return fail(p, PAGE_DEF_ERR_BUILTIN_ONLY, "\"%s\" is only for built-in pages", tb);
      }
    }
  }
  return fail(p, PAGE_DEF_ERR_UNKNOWN_KIND, "unknown widget type \"%s\"%s", tb,
              sb.over ? "..." : "");
}

static bool parse_topic_member(ps_t *p, page_def_widget_t *w) {
  if (!parse_text_member(p, w->topic, PAGE_DEF_TOPIC_MAX)) {
    return false;
  }
  for (const char *c = w->topic; *c; ++c) {
    unsigned char u = (unsigned char)*c;
    if (u == '"') {
      return fail(p, PAGE_DEF_ERR_BAD_TOPIC, "contains '\"'");
    }
    if (u == '\\') {
      return fail(p, PAGE_DEF_ERR_BAD_TOPIC, "contains '\\'");
    }
    if (u < 0x20 || u == 0x7F) {
      return fail(p, PAGE_DEF_ERR_BAD_TOPIC, "contains a control character");
    }
  }
  return true;
}

static bool widget_member(ps_t *p, unsigned idx, void *user) {
  widget_ctx_t *wc = (widget_ctx_t *)user;
  page_def_widget_t *w = wc->w;
  long v;
  switch (idx) {
    case W_TYPE:
      return parse_type_member(p, wc);
    case W_TOPIC:
      return parse_topic_member(p, w);
    case W_LABEL:
      return parse_text_member(p, w->label, PAGE_DEF_LABEL_MAX);
    case W_UNIT:
      return parse_text_member(p, w->unit, PAGE_DEF_UNIT_MAX);
    case W_MIN:
      return parse_double(p, &w->min);
    case W_MAX:
      return parse_double(p, &w->max);
    case W_DECIMALS:
      if (!parse_int(p, 0, PAGE_DEF_DECIMALS_MAX, &v)) {
        return false;
      }
      w->decimals = (int8_t)v;
      return true;
    case W_INVERT:
      return parse_bool(p, &w->invert);
    case W_LANDSCAPE:
      return parse_cell_block(p, &w->landscape);
    default:  // W_PORTRAIT
      p->has_portrait = (uint16_t)(p->has_portrait | (1u << wc->index));
      return parse_cell_block(p, &w->portrait);
  }
}

static bool span_ok(ps_t *p, const page_def_widget_t *w, const page_def_cell_t *c, unsigned i,
                    const char *layout) {
  if (w->kind == PAGE_DEF_KIND_BUTTON_GROUP && c->row_span > 4) {
    path_set(p, "widgets[%u].%s.size", i, layout);
    return fail(p, PAGE_DEF_ERR_BAD_SPAN, "%u rows; a button group allows 1..4",
                (unsigned)c->row_span);
  }
  return true;
}

// The checks that need the whole widget, in the order the spec fixes.
static bool finish_widget(ps_t *p, page_def_widget_t *w, unsigned i, uint32_t seen) {
  if (!(seen & BIT(W_TYPE))) {
    path_set(p, "widgets[%u].type", i);
    return fail(p, PAGE_DEF_ERR_MISSING, "required");
  }
  const char *kind = kKindNames[w->kind];
  for (unsigned f = W_TOPIC; f <= W_INVERT; ++f) {
    bool present = (seen & BIT(f)) != 0;
    if (!present && (kRequired[w->kind] & BIT(f))) {
      path_set(p, "widgets[%u].%s", i, kWidgetKeys[f]);
      return fail(p, PAGE_DEF_ERR_MISSING, "required for %s", kind);
    }
    if (present && !((kRequired[w->kind] | kOptional[w->kind]) & BIT(f))) {
      path_set(p, "widgets[%u].%s", i, kWidgetKeys[f]);
      return fail(p, PAGE_DEF_ERR_FORBIDDEN, "not used by %s", kind);
    }
  }
  if (!(seen & BIT(W_LANDSCAPE))) {
    path_set(p, "widgets[%u].landscape", i);
    return fail(p, PAGE_DEF_ERR_MISSING, "required");
  }
  if (!(seen & BIT(W_LABEL)) && kDefaultLabels[w->kind] != NULL) {
    snprintf(w->label, sizeof(w->label), "%s", kDefaultLabels[w->kind]);
  }
  size_t topic_len = strlen(w->topic);
  size_t base_max = w->kind == PAGE_DEF_KIND_COMMAND_BUTTON ? PAGE_DEF_COMMAND_BASE_MAX
                    : (w->kind == PAGE_DEF_KIND_SELECTABLE || w->kind == PAGE_DEF_KIND_BUTTON_GROUP)
                        ? PAGE_DEF_SELECTABLE_BASE_MAX
                        : PAGE_DEF_TOPIC_MAX;
  if (topic_len > base_max) {
    path_set(p, "widgets[%u].topic", i);
    return fail(p, PAGE_DEF_ERR_BAD_TOPIC, "%lu bytes: a %s's base path is at most %lu",
                (unsigned long)topic_len,
                w->kind == PAGE_DEF_KIND_COMMAND_BUTTON ? "command button" : "selectable",
                (unsigned long)base_max);
  }
  if (kind_has_range(w->kind)) {
    if (!is_finite_double(w->min)) {
      path_set(p, "widgets[%u].min", i);
      return fail(p, PAGE_DEF_ERR_BAD_RANGE, "not a finite number");
    }
    if (!is_finite_double(w->max)) {
      path_set(p, "widgets[%u].max", i);
      return fail(p, PAGE_DEF_ERR_BAD_RANGE, "not a finite number");
    }
    if (!(w->min < w->max)) {
      path_set(p, "widgets[%u].max", i);
      return fail(p, PAGE_DEF_ERR_BAD_RANGE, "min must be less than max");
    }
    w->has_range = true;
  }
  if (!span_ok(p, w, &w->landscape, i, "landscape")) {
    return false;
  }
  if ((seen & BIT(W_PORTRAIT)) && !span_ok(p, w, &w->portrait, i, "portrait")) {
    return false;
  }
  return true;
}

static bool parse_widgets(ps_t *p) {
  if (peek(p) != '[') {
    return mismatch(p, "expected an array");
  }
  ++p->pos;
  skip_ws(p);
  if (peek(p) == ']') {
    ++p->pos;
    return true;
  }
  unsigned count = 0;
  for (;;) {
    if (count == PAGE_DEF_MAX_WIDGETS) {
      if (!is_value_start(peek(p))) {
        return syntax(p, "expected a value");
      }
      return fail(p, PAGE_DEF_ERR_BAD_LENGTH, "%u widgets, at most %u", count + 1,
                  (unsigned)PAGE_DEF_MAX_WIDGETS);
    }
    size_t base = p->path_len;
    path_index(p, count);
    widget_ctx_t wc;
    wc.w = &p->out->widgets[count];
    wc.index = count;
    wc.w->decimals = -1;
    p->out->widget_count = (uint8_t)(count + 1);
    uint32_t seen;
    if (!parse_object(p, kWidgetKeys, W_COUNT, &seen, widget_member, &wc)) {
      return false;
    }
    if (!finish_widget(p, wc.w, count, seen)) {
      return false;
    }
    path_pop(p, base);
    ++count;
    skip_ws(p);
    int c = peek(p);
    if (c == ',') {
      ++p->pos;
      skip_ws(p);
      continue;
    }
    if (c == ']') {
      ++p->pos;
      return true;
    }
    return syntax(p, "expected ',' or ']'");
  }
}

// --- the page --------------------------------------------------------------------------

static bool root_member(ps_t *p, unsigned idx, void *user) {
  (void)user;
  page_def_t *out = p->out;
  long v;
  switch (idx) {
    case ROOT_VERSION:
      if (!parse_int(p, -(long)INT_SATURATE, (long)INT_SATURATE, &v)) {
        return false;
      }
      if (v != PAGE_DEF_VERSION) {
        return fail(p, PAGE_DEF_ERR_UNSUPPORTED_VERSION, "version %ld; this board reads version %d",
                    v, PAGE_DEF_VERSION);
      }
      return true;
    case ROOT_ORDER:
      if (!parse_int(p, PAGE_DEF_ORDER_MIN, PAGE_DEF_ORDER_MAX, &v)) {
        return false;
      }
      out->order = (int16_t)v;
      return true;
    case ROOT_HIDDEN:
      return parse_bool(p, &out->hidden);
    case ROOT_LANDSCAPE:
      return parse_grid_block(p, &out->grid_cols, &out->grid_rows);
    case ROOT_PORTRAIT:
      if (peek(p) == '"') {
        char sb_buf[8];
        sbuf_t sb = {sb_buf, sizeof(sb_buf) - 1, 0, 0, false};
        if (!parse_string(p, &sb)) {
          return false;
        }
        if (sb.over || strcmp(sb_buf, "same") != 0) {
          return fail(p, PAGE_DEF_ERR_BAD_VALUE, "only \"same\" is allowed");
        }
        p->same = true;
        return true;
      }
      if (peek(p) != '{') {
        return mismatch(p, "expected an object or \"same\"");
      }
      return parse_grid_block(p, &out->portrait_grid_cols, &out->portrait_grid_rows);
    default:  // ROOT_WIDGETS
      return parse_widgets(p);
  }
}

static bool cells_overlap(const page_def_cell_t *a, const page_def_cell_t *b) {
  return a->col < b->col + b->col_span && b->col < a->col + a->col_span &&
         a->row < b->row + b->row_span && b->row < a->row + a->row_span;
}

// A layout's cells against its grid, then against each other.
static bool check_off_grid(ps_t *p, const page_def_t *out, bool portrait) {
  unsigned cols = portrait ? out->portrait_grid_cols : out->grid_cols;
  unsigned rows = portrait ? out->portrait_grid_rows : out->grid_rows;
  for (unsigned i = 0; i < out->widget_count; ++i) {
    const page_def_cell_t *c = portrait ? &out->widgets[i].portrait : &out->widgets[i].landscape;
    if ((unsigned)(c->col + c->col_span) > cols) {
      path_set(p, "widgets[%u].%s", i, portrait ? "portrait" : "landscape");
      return fail(p, PAGE_DEF_ERR_OFF_GRID, "columns %u..%u run past the %u-column grid",
                  (unsigned)c->col, (unsigned)(c->col + c->col_span), cols);
    }
    if ((unsigned)(c->row + c->row_span) > rows) {
      path_set(p, "widgets[%u].%s", i, portrait ? "portrait" : "landscape");
      return fail(p, PAGE_DEF_ERR_OFF_GRID, "rows %u..%u run past the %u-row grid",
                  (unsigned)c->row, (unsigned)(c->row + c->row_span), rows);
    }
  }
  return true;
}

static bool check_overlap(ps_t *p, const page_def_t *out, bool portrait) {
  for (unsigned j = 1; j < out->widget_count; ++j) {
    const page_def_cell_t *b = portrait ? &out->widgets[j].portrait : &out->widgets[j].landscape;
    for (unsigned i = 0; i < j; ++i) {
      const page_def_cell_t *a = portrait ? &out->widgets[i].portrait : &out->widgets[i].landscape;
      if (cells_overlap(a, b)) {
        path_set(p, "widgets[%u].%s", j, portrait ? "portrait" : "landscape");
        return fail(p, PAGE_DEF_ERR_OVERLAP, "overlaps widgets[%u]", i);
      }
    }
  }
  return true;
}

// What can only be checked once the whole document has been read.
static bool finish_page(ps_t *p, uint32_t seen) {
  page_def_t *out = p->out;
  static const unsigned required[] = {ROOT_VERSION, ROOT_ORDER, ROOT_LANDSCAPE, ROOT_PORTRAIT,
                                      ROOT_WIDGETS};
  for (size_t k = 0; k < sizeof(required) / sizeof(required[0]); ++k) {
    if (!(seen & (1u << required[k]))) {
      path_set(p, "%s", kRootKeys[required[k]]);
      return fail(p, PAGE_DEF_ERR_MISSING, "required");
    }
  }
  if (out->widget_count == 0) {
    path_set(p, "widgets");
    return fail(p, PAGE_DEF_ERR_BAD_LENGTH, "no widgets, at least 1");
  }
  for (unsigned i = 0; i < out->widget_count; ++i) {
    bool has = (p->has_portrait & (1u << i)) != 0;
    if (!p->same && !has) {
      path_set(p, "widgets[%u].portrait", i);
      return fail(p, PAGE_DEF_ERR_MISSING, "required");
    }
    if (p->same && has) {
      path_set(p, "widgets[%u].portrait", i);
      return fail(p, PAGE_DEF_ERR_FORBIDDEN, "not allowed with \"portrait\": \"same\"");
    }
  }
  if (p->same) {
    out->portrait_same = true;
    out->portrait_grid_cols = out->grid_cols;
    out->portrait_grid_rows = out->grid_rows;
    for (unsigned i = 0; i < out->widget_count; ++i) {
      out->widgets[i].portrait = out->widgets[i].landscape;
    }
  }
  if (!check_off_grid(p, out, false) || (!p->same && !check_off_grid(p, out, true))) {
    return false;
  }
  return check_overlap(p, out, false) && (p->same || check_overlap(p, out, true));
}

bool page_def_parse(const char *json, size_t len, page_def_t *out, page_def_error_t *err) {
  page_def_error_t scratch;
  if (err == NULL) {
    err = &scratch;
  }
  memset(out, 0, sizeof(*out));
  err->code = PAGE_DEF_OK;
  err->path[0] = '\0';
  err->detail[0] = '\0';

  ps_t p;
  p.s = json;
  p.len = len;
  p.pos = 0;
  p.out = out;
  p.err = err;
  p.path[0] = '\0';
  p.path_len = 0;
  p.same = false;
  p.has_portrait = 0;

  if (len > PAGE_DEF_MAX_BYTES) {
    return fail(&p, PAGE_DEF_ERR_TOO_LARGE, "%lu bytes, at most %d", (unsigned long)len,
                PAGE_DEF_MAX_BYTES);
  }
  if (len >= 3 && (unsigned char)json[0] == 0xEF && (unsigned char)json[1] == 0xBB &&
      (unsigned char)json[2] == 0xBF) {
    p.pos = 3;
  }
  skip_ws(&p);
  if (p.pos >= len) {
    return syntax(&p, "empty document");
  }
  uint32_t seen;
  if (!parse_object(&p, kRootKeys, ROOT_COUNT, &seen, root_member, NULL)) {
    return false;
  }
  skip_ws(&p);
  if (p.pos != len) {
    return syntax(&p, "unexpected data after the document");
  }
  return finish_page(&p, seen);
}

// --- page key --------------------------------------------------------------------------

// printf-style like fail() above, so every key failure formats its detail here.
static bool key_fail(page_def_error_t *err, const char *fmt, ...) {
  if (err != NULL) {
    err->code = PAGE_DEF_ERR_BAD_KEY;
    err->path[0] = '\0';
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err->detail, sizeof(err->detail), fmt, ap);
    va_end(ap);
  }
  return false;
}

bool page_def_check_key(const char *key, size_t len, page_def_error_t *err) {
  if (err != NULL) {
    err->code = PAGE_DEF_OK;
    err->path[0] = '\0';
    err->detail[0] = '\0';
  }
  if (len == 0) {
    return key_fail(err, "empty, at least 1 byte");
  }
  if (len > PAGE_DEF_KEY_MAX) {
    return key_fail(err, "%lu bytes, at most %d", (unsigned long)len, PAGE_DEF_KEY_MAX);
  }
  for (size_t i = 0; i < len;) {
    uint32_t cp;
    size_t n = utf8_decode((const unsigned char *)key + i, len - i, &cp);
    if (n == 0) {
      return key_fail(err, "invalid UTF-8");
    }
    if (cp == '/') {
      return key_fail(err, "contains '/'");
    }
    if (cp == '"') {
      return key_fail(err, "contains '\"'");
    }
    if (cp == '\\') {
      return key_fail(err, "contains '\\'");
    }
    if (cp < 0x20 || cp == 0x7F) {
      return key_fail(err, "contains a control character");
    }
    i += n;
  }
  if (len >= sizeof(PAGE_DEF_CAMERA_KEY_PREFIX) - 1 &&
      memcmp(key, PAGE_DEF_CAMERA_KEY_PREFIX, sizeof(PAGE_DEF_CAMERA_KEY_PREFIX) - 1) == 0) {
    return key_fail(err, "starts with \"Cam:\", which is reserved for cameras");
  }
  return true;
}

// --- error text ------------------------------------------------------------------------

static size_t bounded_len(const char *s, size_t max) {
  size_t n = 0;
  while (n < max && s[n] != '\0') {
    ++n;
  }
  return n;
}

size_t page_def_error_format(const page_def_error_t *err, char *out, size_t out_size) {
  if (out == NULL || out_size == 0) {
    return 0;
  }
  size_t path_len = bounded_len(err->path, sizeof(err->path));
  const char *path = path_len > 0 ? err->path : "(root)";
  if (path_len == 0) {
    path_len = strlen(path);
  }
  size_t detail_len = bounded_len(err->detail, sizeof(err->detail));
  size_t n = 0;
  const size_t room = out_size - 1;
  size_t k = path_len < room ? path_len : room;
  memcpy(out, path, k);
  n = k;
  if (n < room) {
    out[n++] = ':';
  }
  if (n < room) {
    out[n++] = ' ';
  }
  k = detail_len < room - n ? detail_len : room - n;
  memcpy(out + n, err->detail, k);
  n += k;
  out[n] = '\0';
  return n;
}
