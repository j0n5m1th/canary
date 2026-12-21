#pragma once

// Pure parser and validator for one custom page definition: the JSON document
// a robot program publishes as the string value of /Canary/Pages/<key> (page
// schema version 1, docs/nt4-api.md "Custom pages"; docs/nt4-pages.schema.json is the
// machine-readable form of the same rules).
//
// The format is strict: the firmware fills nothing in. A field is either
// required, or optional where leaving it out means "off/none" (`hidden`,
// `unit`, `invert`). Unknown and duplicate keys are errors. The first problem
// found is reported as a stable code plus the JSON path it is at
// (`widgets[2].landscape.size[0]`), and page_def_error_format() turns that into
// the one-line `path: reason` text the board publishes.
//
// No dependency on LVGL, lwIP, NT4 or the Pico SDK, no allocation, no libc
// strtod (newlib's mallocs): host-testable, and flash-resident on the board
// (it runs once per page definition received, never per main-loop iteration).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// --- limits (docs/nt4-pages.schema.json repeats these; tests/scripts/test_page_schema.py
// checks the two agree) -----------------------------------------------------------------

#define PAGE_DEF_VERSION 1          // the only schema version this parser accepts
#define PAGE_DEF_MAX_BYTES 8000     // longest JSON text accepted (whitespace included)
#define PAGE_DEF_MAX_WIDGETS 9      // = PAGE_MAX_WIDGETS (src/pages/page.h)
#define PAGE_DEF_GRID_MAX 8         // grid columns / rows: 1..8
#define PAGE_DEF_ORDER_MIN (-1000)  // page `order`
#define PAGE_DEF_ORDER_MAX 1000
#define PAGE_DEF_KEY_MAX 31      // page key (the topic's last segment), bytes
#define PAGE_DEF_TOPIC_MAX 63    // widget `topic`, bytes
#define PAGE_DEF_LABEL_MAX 31    // widget `label`, bytes
#define PAGE_DEF_UNIT_MAX 7      // widget `unit`, bytes
#define PAGE_DEF_DECIMALS_MAX 6  // widget `decimals`: 0..6
// A command button's topic is a base path; the widget subscribes `<topic>/running`.
#define PAGE_DEF_COMMAND_BASE_MAX (PAGE_DEF_TOPIC_MAX - 8)  // strlen("/running")
// A selectable's topic is a base path; the widget reads `<topic>/selected/value`.
#define PAGE_DEF_SELECTABLE_BASE_MAX (PAGE_DEF_TOPIC_MAX - 15)  // strlen("/selected/value")
// Every camera page's key starts with this; no custom page may (src/page_keys.h).
#define PAGE_DEF_CAMERA_KEY_PREFIX "Cam:"

// --- the parsed page -----------------------------------------------------------------------

// The widget kinds a custom page may use: the `type` strings, in this order, are
// page_def_kind_name()'s. The list itself is page_kinds.def (one line per kind, with everything the
// parser and the loader know about it); this enum is generated from it. Board-only kinds (the swerve
// diagram, the field map, ...) are reported as PAGE_DEF_ERR_BUILTIN_ONLY, never parsed.
typedef enum {
#define PAGE_KIND(id, ...) PAGE_DEF_KIND_##id,
#include "page_kinds.def"
#undef PAGE_KIND
  PAGE_DEF_KIND_COUNT
} page_def_kind_t;

// A widget's place on one layout's grid: top-left cell and span, all in cells.
typedef struct {
  uint8_t col;
  uint8_t row;
  uint8_t col_span;
  uint8_t row_span;
} page_def_cell_t;

typedef struct {
  page_def_kind_t kind;
  char topic[PAGE_DEF_TOPIC_MAX + 1];  // "" for a kind that reads no topic (can_status, presets)
  char label[PAGE_DEF_LABEL_MAX + 1];
  char unit[PAGE_DEF_UNIT_MAX + 1];  // "" when absent
  double min;                        // meaningful only when has_range
  double max;
  bool has_range;   // number_bar, radial_gauge, number_slider
  int8_t decimals;  // -1 when the kind takes none
  bool invert;      // boolean only; false when absent
  page_def_cell_t landscape;
  page_def_cell_t portrait;  // equal to landscape when the page is "same"
} page_def_widget_t;

typedef struct {
  int16_t order;
  bool hidden;
  uint8_t grid_cols;  // landscape grid
  uint8_t grid_rows;
  bool portrait_same;          // `"portrait": "same"`: one layout for both holds
  uint8_t portrait_grid_cols;  // equal to grid_cols/grid_rows when portrait_same
  uint8_t portrait_grid_rows;
  uint8_t widget_count;  // 1..PAGE_DEF_MAX_WIDGETS
  page_def_widget_t widgets[PAGE_DEF_MAX_WIDGETS];
} page_def_t;

// --- errors --------------------------------------------------------------------------------

// Stable codes: page_def_error_code_name() is what the test corpus's .expect files
// and tooling match on (the prose in page_def_error_t::detail may change).
typedef enum {
  PAGE_DEF_OK = 0,
  PAGE_DEF_ERR_TOO_LARGE,            // "too_large": the text is over PAGE_DEF_MAX_BYTES
  PAGE_DEF_ERR_SYNTAX,               // "syntax": not well-formed JSON (incl. trailing data)
  PAGE_DEF_ERR_BAD_STRING,           // "bad_string": invalid UTF-8, control character,
                                     //   \u0000, bad escape or lone surrogate in a string
  PAGE_DEF_ERR_WRONG_TYPE,           // "wrong_type": e.g. a string where a number goes, null
  PAGE_DEF_ERR_UNKNOWN_KEY,          // "unknown_key"
  PAGE_DEF_ERR_DUPLICATE_KEY,        // "duplicate_key"
  PAGE_DEF_ERR_MISSING,              // "missing": a required field is absent
  PAGE_DEF_ERR_FORBIDDEN,            // "forbidden": a field this kind/page does not take
  PAGE_DEF_ERR_NOT_INTEGER,          // "not_integer": a fraction or exponent where an int goes
  PAGE_DEF_ERR_OUT_OF_RANGE,         // "out_of_range": a number outside its allowed range
  PAGE_DEF_ERR_BAD_LENGTH,           // "bad_length": a string empty or over its byte limit,
                                     //   or an array with the wrong number of elements
  PAGE_DEF_ERR_BAD_VALUE,            // "bad_value": a string not among the allowed ones
                                     //   (`portrait` other than "same")
  PAGE_DEF_ERR_UNSUPPORTED_VERSION,  // "unsupported_version"
  PAGE_DEF_ERR_UNKNOWN_KIND,         // "unknown_kind"
  PAGE_DEF_ERR_BUILTIN_ONLY,         // "builtin_only": a board-only widget kind
  PAGE_DEF_ERR_BAD_TOPIC,            // "bad_topic": a character NT4 names cannot hold, or a
                                     //   base path too long for the topic the widget derives
  PAGE_DEF_ERR_BAD_SPAN,             // "bad_span": a span this kind does not allow
  PAGE_DEF_ERR_OFF_GRID,             // "off_grid": the cell runs past the grid
  PAGE_DEF_ERR_OVERLAP,              // "overlap": two widgets share a cell in one layout
  PAGE_DEF_ERR_BAD_RANGE,            // "bad_range": min/max not finite, or min >= max
  PAGE_DEF_ERR_BAD_KEY,              // "bad_key": page key (page_def_check_key())
  PAGE_DEF_ERR_COUNT
} page_def_error_code_t;

#define PAGE_DEF_ERROR_PATH_MAX 48
#define PAGE_DEF_ERROR_DETAIL_MAX 64

typedef struct {
  page_def_error_code_t code;
  // Where: a JSON path such as "widgets[2].landscape.size[0]", "" for the
  // document itself.
  char path[PAGE_DEF_ERROR_PATH_MAX];
  // What, for people: "9 is out of range 1..8". Never contains a newline.
  char detail[PAGE_DEF_ERROR_DETAIL_MAX];
} page_def_error_t;

// --- API -----------------------------------------------------------------------------------

// Parses and validates json[0, len) (not NUL-terminated; it may point straight
// into the receive buffer). On success fills *out and returns true. On failure
// returns false and fills *err with the first problem found; *out is then
// unspecified (but was written: callers that must keep a previous version parse
// into a scratch copy). *out is zeroed before anything is written, so two
// successful parses of equivalent documents (whitespace, key order) compare equal
// with memcmp.
bool page_def_parse(const char *json, size_t len, page_def_t *out, page_def_error_t *err);

// Checks a page key (the part of the topic name after "/Canary/Pages/"): 1 to
// PAGE_DEF_KEY_MAX bytes of valid UTF-8, no '/', no character an NT4 name
// cannot hold ('"', '\\', control characters, DEL), and not starting with
// PAGE_DEF_CAMERA_KEY_PREFIX. Built-in key collisions are the caller's check
// (it knows the built-in table). PAGE_DEF_ERR_BAD_KEY with path "" on failure.
bool page_def_check_key(const char *key, size_t len, page_def_error_t *err);

// "boolean", "numeric", ... (the `type` strings); nullptr for an out-of-range kind.
const char *page_def_kind_name(page_def_kind_t kind);

// A preset kind's default label (used when the widget has no `label`); nullptr for every other kind.
const char *page_def_kind_default_label(page_def_kind_t kind);

// How a widget kind uses one of its members ("topic", "label", "min", "max", "decimals", "unit",
// "invert"): 0 = forbidden, 1 = optional, 2 = required. For tools that build pages (the web page
// builder asks this instead of keeping its own copy of the table); the firmware does not call it.
int page_def_kind_member_use(page_def_kind_t kind, const char *member);

// "too_large", "syntax", ...; nullptr for an out-of-range code.
const char *page_def_error_code_name(page_def_error_code_t code);

// Writes "path: detail" (the path "(root)" when empty) into out, NUL-terminated
// and truncated to out_size. Returns the length written.
size_t page_def_error_format(const page_def_error_t *err, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
