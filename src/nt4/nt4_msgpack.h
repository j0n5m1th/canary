#pragma once

// Minimal MessagePack decoding primitives used by the NT4 binary protocol.
// Pure functions: no I/O, no globals, no dependency on lwIP/pico headers.
// Each reader advances *pos past the value it consumed and returns false
// (leaving *pos in an undefined position) if the buffer doesn't contain a
// complete, well-formed value of the requested kind.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Reads an unsigned integer (positive fixint or uint8/16/32/64). The signed
// markers int8/16/32/64 also decode while their value is non-negative --
// ntcore stamps binary-frame records with a full-width 0xD3 timestamp -- but
// a negative value fails rather than wrapping to a huge positive.
bool nt4_msgpack_read_uint(const uint8_t *data, size_t len, size_t *pos, uint64_t *value);

// Reads a signed integer (fixint, or int8/16/32/64 / uint8/16/32/64 widths).
bool nt4_msgpack_read_int(const uint8_t *data, size_t len, size_t *pos, int64_t *value);

// Reads a float64 (0xCB marker only; float32 is not used by NT4).
bool nt4_msgpack_read_double(const uint8_t *data, size_t len, size_t *pos, double *value);

// Reads a str (fixstr/str8/str16/str32) into out, NUL-terminated. Fails if
// the string (plus NUL) would not fit in out_size.
bool nt4_msgpack_read_string(const uint8_t *data, size_t len, size_t *pos, char *out,
                             size_t out_size);

// Reads a str (fixstr/str8/str16/str32) without copying it: *out points at
// its text inside data (NOT NUL-terminated), *out_len is its byte length.
// The pointer is only as long-lived as data itself.
bool nt4_msgpack_read_string_view(const uint8_t *data, size_t len, size_t *pos, const char **out,
                                  size_t *out_len);

// Reads a bin (bin8/bin16/bin32) byte string into out, unmodified --
// not NUL-terminated, since this carries arbitrary binary data (e.g. a
// WPILib struct-encoded NT4 value, wire type 5/"raw"). *out_len receives
// the number of bytes written. Fails if the bin value's length would not
// fit in out_size.
bool nt4_msgpack_read_raw(const uint8_t *data, size_t len, size_t *pos, uint8_t *out,
                          size_t out_size, size_t *out_len);

// Reads a bin (bin8/bin16/bin32) without copying it: *out points into data.
bool nt4_msgpack_read_raw_view(const uint8_t *data, size_t len, size_t *pos, const uint8_t **out,
                               size_t *out_len);

typedef enum {
  NT4_MSGPACK_SKIP_OK,         // *pos is now just past the value
  NT4_MSGPACK_SKIP_TRUNCATED,  // the buffer ends inside the value
  NT4_MSGPACK_SKIP_MALFORMED,  // not valid msgpack (or nested deeper than 8)
} nt4_msgpack_skip_result_t;

// Steps over one complete value of any msgpack type (nested arrays and maps
// included) without decoding it. Used to step over a value this client has
// no decoder for, and to find where a record ends before decoding it. On
// anything but NT4_MSGPACK_SKIP_OK, *pos is undefined.
nt4_msgpack_skip_result_t nt4_msgpack_skip(const uint8_t *data, size_t len, size_t *pos);

// Three string[] readers, one per overflow policy (the suffix names it):
//   _strict       too many / too long for the buffer: fail, write nothing usable.
//   _keep_prefix  keep only elements with a prefix; what does not fit is dropped and counted.
//   _keep_fitting keep every element that fits the count/length/buffer limits; the rest is
//                 dropped and counted.
// Reads an array (fixarray/array16/array32) of str elements -- NT4's
// "string[]" wire type (e.g. WPILib CameraServer's
// "/CameraPublisher/<name>/streams"). Each element is written
// NUL-terminated into out, back-to-back (element i starts right after
// element (i-1)'s NUL) -- a caller reads element N by re-splitting out on
// NUL bytes up to *out_total_len, the same "packed strings in one buffer"
// scheme nt4_topics.c's string-array storage reuses. Fails (writing
// nothing usable) if the array has more than max_elements entries, or any
// element -- including its separating NUL -- would not fit in out_size.
bool nt4_msgpack_read_string_array_strict(const uint8_t *data, size_t len, size_t *pos,
                                          uint8_t *out, size_t out_size, size_t max_elements,
                                          size_t *out_element_count, size_t *out_total_len);

// Retention-filtering variant of the above, used by the NT4 binary-frame
// decoder. Elements whose text does not start with keep_prefix
// (case-sensitive; NULL or "" keeps everything) are consumed and discarded.
// Kept elements are packed as above, but a kept element that does not fit
// (max_elements reached or out_size exhausted) is also consumed and dropped
// instead of failing: the FIRST elements that fit are retained, the rest are
// counted in *out_dropped (may be NULL). Always advances *pos past the whole
// array when it returns true. Fails only on a malformed encoding (bad array
// header, non-str element, or a truncated buffer).
bool nt4_msgpack_read_string_array_keep_prefix(const uint8_t *data, size_t len, size_t *pos,
                                               uint8_t *out, size_t out_size, size_t max_elements,
                                               const char *keep_prefix, size_t *out_element_count,
                                               size_t *out_total_len, size_t *out_dropped);

// Option-list variant (Selectable): keeps EVERY element, in order,
// that is at most max_element_len bytes while fewer than max_elements are
// kept and it fits out_size; anything else is consumed and counted in
// *out_dropped (may be NULL). Never fails because of size, only on a
// malformed encoding. Packed like the functions above.
bool nt4_msgpack_read_string_array_keep_fitting(const uint8_t *data, size_t len, size_t *pos,
                                                uint8_t *out, size_t out_size, size_t max_elements,
                                                size_t max_element_len, size_t *out_element_count,
                                                size_t *out_total_len, size_t *out_dropped);

// Writes value as a str (fixstr/str8/str16, chosen by length) into out.
// Returns the number of bytes written, or 0 if value_len exceeds what a
// str16 can express (0xFFFF) or the encoding wouldn't fit in
// out_capacity.
size_t nt4_msgpack_write_string(const char *value, size_t value_len, uint8_t *out,
                                size_t out_capacity);

// Writes value as a full-width msgpack uint64 (0xCF tag + 8 big-endian
// bytes) into out. Returns 9, or 0 if out_capacity < 9. Always the
// full-width form rather than msgpack's more compact encodings for
// smaller values -- simpler to get right than a width-selecting encoder,
// and correct either way: NT4 servers accept any valid msgpack integer
// encoding for an integer-typed field, not just the shortest one.
size_t nt4_msgpack_write_uint(uint64_t value, uint8_t *out, size_t out_capacity);

#ifdef __cplusplus
}
#endif
