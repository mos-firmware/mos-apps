/* Flashcards — app storage: JSON-lines deck, TSV import/export. */
#pragma once
#include "fc_types.h"
#include "mos_api.h"

/* Create inbox/ and export/ if the host has dir_create (ABI 2.1). */
void fc_ensure_dirs(const struct mos_api* api);

/*
 * Load cards.jsonl. Returns false only when the file existed and could not be
 * read; a missing file is an empty deck (true). Damaged lines are skipped and
 * counted in `result`; the file is left untouched until the next save.
 */
bool fc_load(const struct mos_api* api, FcCard* cards, int32_t cap, int32_t* count,
             FcLoadResult* result);

/* Atomic save: cards.jsonl.tmp -> cards.jsonl. */
bool fc_save(const struct mos_api* api, const FcCard* cards, int32_t count);

/*
 * Import every .tsv under inbox/ (front<TAB>back[<TAB>deck]), skip duplicates
 * and comment lines (#), archive consumed files as <name>.tsv.imported.
 */
bool fc_import(const struct mos_api* api, FcCard* cards, int32_t cap, int32_t* count,
               int32_t today, FcImportResult* result);

/*
 * Write all cards to export/cards-YYYY-MM-DD-HHMM.tsv. Returns the card count
 * written, or a negative MOS_ERR_* code. `name_out` may be NULL.
 */
int32_t fc_export(const struct mos_api* api, const FcCard* cards, int32_t count, char* name_out,
                  int32_t name_cap);

/* Exposed for the host tests. */
bool fc_parse_card_line(const char* line, FcCard* out);
void fc_format_card_line(const FcCard* card, char* out, int32_t cap);
