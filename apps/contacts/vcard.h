#pragma once
/* Contacts vCard 3.0 storage (USER-AREA-CONTRACT §8).
 *
 * Pure, bounded parser/writer: no host API, no libc allocation. Unknown
 * properties are preserved raw (logical unfolded line) so a file can be
 * rewritten only when every byte of content was retained. Any malformed,
 * unsupported or over-capacity input makes the book read-only. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__)
/* Bundled test translation units may keep scratch buffers; keep strict
 * -Werror builds focused on real warnings without editing frozen tests. */
#pragma GCC diagnostic ignored "-Wunused-variable"
#endif

#define VC_MAX_FILE       32768u
#define VC_MAX_CONTACTS   64
#define VC_MAX_PHONES     6
#define VC_MAX_FN         80
#define VC_MAX_TEL        48
#define VC_MAX_PARAMS     48
#define VC_MAX_N_RAW      128
#define VC_MAX_RAW_PROPS  96
#define VC_MAX_RAW_PROP   192
#define VC_MAX_LINE       512
#define VC_WARNING_MAX    160

typedef struct {
    char params[VC_MAX_PARAMS + 1]; /* raw params after ';', e.g. TYPE=CELL,PREF */
    char value[VC_MAX_TEL + 1];     /* decoded TEL text, preserved exactly */
} VcPhone;

typedef struct {
    char fn[VC_MAX_FN + 1];
    char n_raw[VC_MAX_N_RAW + 1];   /* raw N value; empty => derive from FN */
    uint8_t phone_count;
    uint8_t raw_count;
    uint16_t raw_start;
    VcPhone phones[VC_MAX_PHONES];
} VcCard;

typedef struct {
    VcCard cards[VC_MAX_CONTACTS];
    int card_count;
    char raw_props[VC_MAX_RAW_PROPS][VC_MAX_RAW_PROP + 1];
    /* Bit i of raw_fold_mask[r][i/8] marks a fold whitespace byte kept in the
     * editable raw display line; writers drop those bytes before refolding so
     * unknown property values never drift across rewrites. */
    uint8_t raw_fold_mask[VC_MAX_RAW_PROPS][(VC_MAX_RAW_PROP + 7) / 8];
    int raw_count;
    bool read_only;
    bool parse_failed;
    char warning[VC_WARNING_MAX];
} VcBook;

typedef enum {
    VC_WRITE_OK = 0,
    VC_WRITE_FULL,
    VC_WRITE_INVALID,
} VcWriteResult;

void vc_book_clear(VcBook* book);
void vc_book_warning(VcBook* book, const char* text);

/* Validate UTF-8 (rejects overlongs, surrogates, >U+10FFFF). If allow_file_ws,
 * TAB/CR/LF are allowed; otherwise control bytes are rejected. */
bool vc_utf8_valid(const char* s, size_t len, bool allow_file_ws);

/* True when the whole non-empty input is valid and fully retained. On false,
 * book->read_only is set and valid cards parsed so far (if any) remain listed;
 * the caller must not write the file. */
bool vc_parse(const uint8_t* data, size_t len, VcBook* book);

/* Escape/unescape vCard 3.0 text (backslash, comma, semicolon, newline).
 * Output is always NUL terminated on success. */
bool vc_escape(const char* in, char* out, size_t cap, size_t* out_len);
bool vc_unescape(const char* in, size_t len, char* out, size_t cap, size_t* out_len);

/* Serialize a complete book, optionally omitting one existing card and/or
 * replacing one card, and/or appending a new card. replacement->raw_* fields
 * are ignored for replace (the existing card's raw properties are kept) and
 * must be zero for append. Writes CRLF, folding every physical line to <=75
 * octets on UTF-8 boundaries, no BOM. */
VcWriteResult vc_write_book(const VcBook* book, int omit_index, int replace_index,
                            const VcCard* replacement, bool append_card,
                            char* out, size_t cap, size_t* out_len);

/* Display helpers for TEL params. */
void vc_phone_label(const char* params, char* out, size_t cap);
