/* book.json v1 parsing and chapter-level read-along mapping. */
#include <string.h>

#include "ab_book.h"
#include "ab_json.h"

static bool ab_book_fail(AbBook* book, const char* message) {
    char folder[AB_NAME_MAX + 1];
    ab_copy(folder, sizeof(folder), book->folder);
    ab_book_init(book, folder);
    ab_book_set_warn(book, message);
    return false;
}

void ab_book_init(AbBook* book, const char* folder) {
    memset(book, 0, sizeof(*book));
    ab_copy(book->folder, sizeof(book->folder), folder != NULL ? folder : "");
    ab_copy(book->title, sizeof(book->title), book->folder);
}

void ab_book_set_warn(AbBook* book, const char* message) {
    book->warn[0] = '\0';
    ab_book_add_warn(book, message);
}

void ab_book_add_warn(AbBook* book, const char* message) {
    ab_warn_add(book->warn, sizeof(book->warn), message);
}

void ab_chapter_default_title(AbChapter* chapter) {
    ab_base_stem(chapter->audio, chapter->title, sizeof(chapter->title));
}

static void ab_sort_range(AbChapter* items, int32_t count) {
    for (int32_t i = 1; i < count; ++i) {
        AbChapter key = items[i];
        int32_t j = i - 1;
        while (j >= 0 && ab_natural_cmp(items[j].audio, key.audio) > 0) {
            items[j + 1] = items[j];
            --j;
        }
        items[j + 1] = key;
    }
}

void ab_sort_chapters(AbBook* book) {
    ab_sort_range(book->chapters, book->chapter_count);
}

static bool ab_audio_fits_folder(const AbBook* book, const char* audio) {
    char full[AB_PATH_MAX + 1];
    full[0] = '\0';
    if (!ab_cat(full, sizeof(full), "user/audiobooks/") ||
        !ab_cat(full, sizeof(full), book->folder) || !ab_cat(full, sizeof(full), "/") ||
        !ab_cat(full, sizeof(full), audio)) {
        return false;
    }
    return strlen(full) <= AB_PATH_MAX;
}

static bool ab_epub_fits(const char* epub) {
    return strlen(epub) + strlen("user/") <= AB_PATH_MAX;
}

/* Trim the "unknown field" path: skip one value or fail. */
static bool ab_skip(AbJson* j) {
    return ab_json_skip_value(j);
}

static bool ab_parse_chapters(AbJson* j, AbBook* book) {
    if (!ab_json_expect(j, '[')) {
        return ab_book_fail(book, "book.json has no valid chapters array");
    }
    book->chapter_count = 0;
    ab_json_ws(j);
    if (j->p < j->end && *j->p == ']') {
        ++j->p;
        return true;
    }
    while (true) {
        if (book->chapter_count >= AB_MAX_CHAPTERS) {
            return ab_book_fail(book, "book.json has too many chapters");
        }
        if (!ab_json_expect(j, '{')) {
            return ab_book_fail(book, "book.json chapter is not an object");
        }
        AbChapter* chapter = &book->chapters[book->chapter_count];
        memset(chapter, 0, sizeof(*chapter));
        bool have_audio = false;
        ab_json_ws(j);
        if (j->p < j->end && *j->p == '}') {
            ++j->p;
        } else {
            while (true) {
                char key[24];
                bool key_over = false;
                if (!ab_json_string(j, key, sizeof(key), &key_over) ||
                    !ab_json_expect(j, ':')) {
                    return ab_book_fail(book, "book.json chapter is malformed");
                }
                if (!key_over && strcmp(key, "audio") == 0) {
                    char tmp[AB_PATH_MAX + 2];
                    bool over = false;
                    if (!ab_json_string(j, tmp, sizeof(tmp), &over)) {
                        return ab_book_fail(book, "book.json chapter audio is malformed");
                    }
                    if (over || !ab_valid_rel_path(tmp, true) ||
                        !ab_audio_fits_folder(book, tmp)) {
                        return ab_book_fail(book, "book.json has an invalid chapter audio path");
                    }
                    ab_copy(chapter->audio, sizeof(chapter->audio), tmp);
                    have_audio = true;
                } else if (!key_over && strcmp(key, "title") == 0) {
                    char tmp[AB_TITLE_MAX + 2];
                    bool over = false;
                    if (!ab_json_string(j, tmp, sizeof(tmp), &over)) {
                        return ab_book_fail(book, "book.json chapter title is not a string");
                    }
                    ab_copy(chapter->title, sizeof(chapter->title), tmp);
                    if (over) {
                        ab_book_add_warn(book, "chapter title truncated");
                    }
                } else if (!key_over &&
                           (strcmp(key, "spine") == 0 || strcmp(key, "chapter") == 0 ||
                            strcmp(key, "offset") == 0)) {
                    int64_t value = 0;
                    bool is_int = false;
                    bool parsed = ab_json_integer(j, &value, &is_int);
                    if (!parsed) {
                        if (!ab_skip(j)) {
                            return ab_book_fail(book, "book.json mapping value is malformed");
                        }
                        chapter->map_error = true;
                    } else if (!is_int || value < 0 || value > AB_MAP_INDEX_MAX) {
                        chapter->map_error = true;
                    } else if (key[0] == 's') {
                        chapter->has_spine = true;
                        chapter->spine = (int32_t)value;
                    } else if (key[0] == 'c') {
                        chapter->has_chapter = true;
                        chapter->chapter = (int32_t)value;
                    } else {
                        chapter->has_offset = true;
                        chapter->offset = (int32_t)value;
                    }
                } else if (!ab_skip(j)) {
                    return ab_book_fail(book, "book.json chapter has a malformed field");
                }
                ab_json_ws(j);
                if (j->p < j->end && *j->p == ',') {
                    ++j->p;
                    continue;
                }
                if (j->p < j->end && *j->p == '}') {
                    ++j->p;
                    break;
                }
                return ab_book_fail(book, "book.json chapter is malformed");
            }
        }
        if (!have_audio) {
            return ab_book_fail(book, "book.json chapter has no audio field");
        }
        if (chapter->title[0] == '\0') {
            ab_chapter_default_title(chapter);
        }
        ++book->chapter_count;
        ab_json_ws(j);
        if (j->p < j->end && *j->p == ',') {
            ++j->p;
            continue;
        }
        if (j->p < j->end && *j->p == ']') {
            ++j->p;
            break;
        }
        return ab_book_fail(book, "book.json chapters array is malformed");
    }
    return true;
}

bool ab_parse_book_json(const char* json, size_t len, AbBook* book) {
    if (json == NULL || len == 0 || len > AB_BOOK_JSON_MAX) {
        return ab_book_fail(book, "book.json is empty or too large");
    }
    AbJson j;
    ab_json_init(&j, json, len);
    if (!ab_json_expect(&j, '{')) {
        return ab_book_fail(book, "book.json is not a JSON object");
    }
    bool have_id = false;
    bool have_chapters = false;
    ab_json_ws(&j);
    if (j.p < j.end && *j.p == '}') {
        ++j.p;
    } else {
        while (true) {
            char key[24];
            bool key_over = false;
            if (!ab_json_string(&j, key, sizeof(key), &key_over) || !ab_json_expect(&j, ':')) {
                return ab_book_fail(book, "book.json is malformed");
            }
            if (!key_over && strcmp(key, "version") == 0) {
                int64_t value = 0;
                bool is_int = false;
                if (!ab_json_integer(&j, &value, &is_int)) {
                    return ab_book_fail(book, "book.json version is malformed");
                }
                if (!is_int) {
                    return ab_book_fail(book, "book.json version is not an integer");
                }
                if (value != 1) {
                    return ab_book_fail(book, "unsupported book.json version");
                }
            } else if (!key_over && strcmp(key, "book_id") == 0) {
                char tmp[AB_BOOK_ID_MAX + 2];
                bool over = false;
                if (!ab_json_string(&j, tmp, sizeof(tmp), &over)) {
                    return ab_book_fail(book, "book.json book_id is malformed");
                }
                if (over || !ab_valid_id(tmp)) {
                    return ab_book_fail(book, "book.json has an invalid book_id");
                }
                ab_copy(book->book_id, sizeof(book->book_id), tmp);
                book->has_id = true;
                have_id = true;
            } else if (!key_over && strcmp(key, "title") == 0) {
                char tmp[AB_TITLE_MAX + 2];
                bool over = false;
                if (!ab_json_string(&j, tmp, sizeof(tmp), &over)) {
                    return ab_book_fail(book, "book.json title is not a string");
                }
                ab_copy(book->title, sizeof(book->title), tmp);
                if (over) {
                    ab_book_add_warn(book, "title truncated");
                }
            } else if (!key_over && strcmp(key, "author") == 0) {
                char tmp[AB_AUTHOR_MAX + 2];
                bool over = false;
                if (!ab_json_string(&j, tmp, sizeof(tmp), &over)) {
                    return ab_book_fail(book, "book.json author is not a string");
                }
                ab_copy(book->author, sizeof(book->author), tmp);
                if (over) {
                    ab_book_add_warn(book, "author truncated");
                }
            } else if (!key_over && strcmp(key, "epub") == 0) {
                char tmp[AB_PATH_MAX + 2];
                bool over = false;
                if (!ab_json_string(&j, tmp, sizeof(tmp), &over)) {
                    return ab_book_fail(book, "book.json epub is not a string");
                }
                if (over || !ab_valid_rel_path(tmp, false) || !ab_epub_fits(tmp) ||
                    !(ab_ends_with_ci(tmp, ".txt") || ab_ends_with_ci(tmp, ".epub"))) {
                    book->epub[0] = '\0';
                    book->text_kind = AB_TEXT_NONE;
                    ab_book_add_warn(book, "invalid text path; read-along off");
                } else {
                    ab_copy(book->epub, sizeof(book->epub), tmp);
                    book->text_kind = ab_ends_with_ci(tmp, ".txt") ? AB_TEXT_TXT
                                                                   : AB_TEXT_EPUB;
                }
            } else if (!key_over && strcmp(key, "chapters") == 0) {
                if (!ab_parse_chapters(&j, book)) {
                    return false;
                }
                have_chapters = true;
            } else if (!ab_skip(&j)) {
                return ab_book_fail(book, "book.json is malformed");
            }
            ab_json_ws(&j);
            if (j.p < j.end && *j.p == ',') {
                ++j.p;
                continue;
            }
            if (j.p < j.end && *j.p == '}') {
                ++j.p;
                break;
            }
            return ab_book_fail(book, "book.json is malformed");
        }
    }
    if (!ab_json_done(&j)) {
        return ab_book_fail(book, "book.json has trailing data");
    }
    if (!have_id) {
        return ab_book_fail(book, "book.json has no book_id");
    }
    if (!have_chapters || book->chapter_count == 0) {
        return ab_book_fail(book, "book.json has no chapters");
    }
    for (int32_t i = 0; i < book->chapter_count; ++i) {
        for (int32_t k = i + 1; k < book->chapter_count; ++k) {
            if (ab_eq(book->chapters[i].audio, book->chapters[k].audio)) {
                ab_book_add_warn(book, "duplicate chapter audio path");
                i = book->chapter_count;
                break;
            }
        }
    }
    book->from_json = true;
    ab_finish_mapping(book);
    return true;
}

bool ab_parse_text_identity(const char* json, size_t len, char* book_id, size_t cap) {
    if (book_id == NULL || cap == 0) {
        return false;
    }
    book_id[0] = '\0';
    if (json == NULL || len == 0 || len > AB_BOOK_JSON_MAX) {
        return false;
    }
    AbJson j;
    ab_json_init(&j, json, len);
    if (!ab_json_expect(&j, '{')) {
        return false;
    }
    char tmp[AB_BOOK_ID_MAX + 1];
    tmp[0] = '\0';
    bool have_id = false;
    ab_json_ws(&j);
    if (j.p < j.end && *j.p == '}') {
        ++j.p;
    } else {
        while (true) {
            char key[24];
            bool key_over = false;
            if (!ab_json_string(&j, key, sizeof(key), &key_over) || !ab_json_expect(&j, ':')) {
                return false;
            }
            if (!key_over && strcmp(key, "version") == 0) {
                int64_t value = 0;
                bool is_int = false;
                if (!ab_json_integer(&j, &value, &is_int) || !is_int || value != 1) {
                    return false;
                }
            } else if (!key_over && strcmp(key, "book_id") == 0) {
                char id[AB_BOOK_ID_MAX + 2];
                bool over = false;
                if (!ab_json_string(&j, id, sizeof(id), &over) || over || !ab_valid_id(id)) {
                    return false;
                }
                ab_copy(tmp, sizeof(tmp), id);
                have_id = true;
            } else if (!key_over &&
                       (strcmp(key, "title") == 0 || strcmp(key, "author") == 0)) {
                char text[AB_TITLE_MAX + 2];
                bool over = false;
                if (!ab_json_string(&j, text, sizeof(text), &over)) {
                    return false;
                }
            } else if (!ab_skip(&j)) {
                return false;
            }
            ab_json_ws(&j);
            if (j.p < j.end && *j.p == ',') {
                ++j.p;
                continue;
            }
            if (j.p < j.end && *j.p == '}') {
                ++j.p;
                break;
            }
            return false;
        }
    }
    if (!ab_json_done(&j) || !have_id) {
        return false;
    }
    ab_copy(book_id, cap, tmp);
    return true;
}

static void ab_map_warn(AbBook* book, bool* once, const char* message) {
    if (once != NULL) {
        if (*once) {
            return;
        }
        *once = true;
    }
    ab_warn_add(book->map_warn, sizeof(book->map_warn), message);
}

static bool ab_map_int_ok(int32_t value) {
    return value >= 0 && value <= AB_MAP_INDEX_MAX;
}

void ab_finish_mapping(AbBook* book) {
    book->map_warn[0] = '\0';
    book->mapping_valid = false;
    book->mapping_enabled = false;
    book->mapping_epub_pending = false;
    for (int32_t i = 0; i < book->chapter_count; ++i) {
        AbChapter* c = &book->chapters[i];
        c->mapped = false;
        c->map_chapter = 0;
        c->map_offset = 0;
        c->map_spine = 0;
    }
    if (book->chapter_count <= 0) {
        return;
    }
    bool any_mapping = false;
    for (int32_t i = 0; i < book->chapter_count; ++i) {
        AbChapter* c = &book->chapters[i];
        if (c->has_spine || c->has_chapter || c->has_offset) {
            any_mapping = true;
        }
    }
    if (book->text_kind == AB_TEXT_NONE) {
        if (any_mapping) {
            ab_map_warn(book, NULL, "mapping ignored: no paired text");
        }
        return;
    }
    bool spine_ignored = false;
    bool chapter_ignored = false;
    bool orphan_offset = false;
    bool bad_value = false;
    bool reversed = false;
    bool duplicate = false;
    bool any = false;
    bool have_prev = false;
    int32_t prev_index = 0;
    int32_t prev_offset = 0;

    for (int32_t i = 0; i < book->chapter_count; ++i) {
        AbChapter* c = &book->chapters[i];
        if (c->map_error) {
            bad_value = true;
        }
        if (book->text_kind == AB_TEXT_TXT) {
            if (c->has_spine) {
                ab_map_warn(book, &spine_ignored, "spine ignored for a .txt pairing");
            }
            if (c->has_offset && !c->has_chapter) {
                ab_map_warn(book, &orphan_offset, "offset without chapter ignored");
            }
            if (!c->has_chapter) {
                continue;
            }
            if (c->map_error || !ab_map_int_ok(c->chapter)) {
                bad_value = true;
                continue;
            }
            int32_t offset = c->has_offset ? c->offset : 0;
            if (c->has_offset && !ab_map_int_ok(c->offset)) {
                bad_value = true;
                continue;
            }
            c->mapped = true;
            c->map_chapter = c->chapter;
            c->map_offset = offset;
            any = true;
            if (have_prev) {
                if (c->chapter < prev_index ||
                    (c->chapter == prev_index && offset < prev_offset)) {
                    reversed = true;
                } else if (c->chapter == prev_index && offset == prev_offset) {
                    duplicate = true;
                }
            }
            have_prev = true;
            prev_index = c->chapter;
            prev_offset = offset;
        } else {
            if (c->has_chapter) {
                ab_map_warn(book, &chapter_ignored, "chapter ignored for an .epub pairing");
            }
            if (c->has_offset && !c->has_spine) {
                ab_map_warn(book, &orphan_offset, "offset without spine ignored");
            }
            if (!c->has_spine) {
                continue;
            }
            if (c->map_error || !ab_map_int_ok(c->spine)) {
                bad_value = true;
                continue;
            }
            c->mapped = true;
            c->map_spine = c->spine;
            any = true;
            if (have_prev) {
                if (c->spine < prev_index) {
                    reversed = true;
                } else if (c->spine == prev_index) {
                    duplicate = true;
                }
            }
            have_prev = true;
            prev_index = c->spine;
        }
    }
    if (!any && !bad_value) {
        ab_map_warn(book, NULL, "no text mapping in book.json");
    }
    if (bad_value) {
        ab_map_warn(book, NULL, "invalid text mapping value; read-along off");
    }
    if (reversed) {
        ab_map_warn(book, NULL, "reversed text mapping; read-along off");
    }
    if (duplicate) {
        ab_map_warn(book, NULL, "duplicate mapped text starts (lowest audio index wins)");
    }
    if (bad_value || reversed || !any) {
        for (int32_t i = 0; i < book->chapter_count; ++i) {
            book->chapters[i].mapped = false;
        }
        return;
    }
    book->mapping_valid = true;
    if (book->text_kind == AB_TEXT_EPUB) {
        book->mapping_epub_pending = true;
        ab_map_warn(book, NULL,
                    "EPUB spine mapping not enabled: reader chapter index is not the OPF spine index yet");
        return;
    }
    book->mapping_enabled = book->text_exists && book->text_identity_ok && book->has_id &&
                            !book->id_conflict;
}

int32_t ab_map_text_to_audio(const AbBook* book, int32_t text_index, int32_t offset) {
    if (book == NULL || !book->mapping_valid || book->text_kind == AB_TEXT_NONE) {
        return -1;
    }
    if (offset < 0) {
        offset = 0;
    }
    int32_t best = -1;
    int32_t best_index = 0;
    int32_t best_offset = 0;
    bool have_best = false;
    for (int32_t i = 0; i < book->chapter_count; ++i) {
        const AbChapter* c = &book->chapters[i];
        if (!c->mapped) {
            continue;
        }
        if (book->text_kind == AB_TEXT_TXT) {
            if (c->map_chapter > text_index) {
                continue;
            }
            if (c->map_chapter == text_index && c->map_offset > offset) {
                continue;
            }
            if (!have_best || c->map_chapter > best_index ||
                (c->map_chapter == best_index && c->map_offset > best_offset)) {
                best = i;
                best_index = c->map_chapter;
                best_offset = c->map_offset;
                have_best = true;
            }
        } else {
            if (c->map_spine > text_index) {
                continue;
            }
            if (!have_best || c->map_spine > best_index) {
                best = i;
                best_index = c->map_spine;
                best_offset = 0;
                have_best = true;
            }
        }
    }
    return best;
}

bool ab_map_audio_to_text(const AbBook* book, int32_t audio_index, int32_t* chapter,
                          int32_t* offset, int32_t* spine) {
    if (chapter != NULL) {
        *chapter = -1;
    }
    if (offset != NULL) {
        *offset = 0;
    }
    if (spine != NULL) {
        *spine = -1;
    }
    if (book == NULL || !book->mapping_valid || book->text_kind == AB_TEXT_NONE ||
        audio_index < 0 || audio_index >= book->chapter_count) {
        return false;
    }
    const AbChapter* c = &book->chapters[audio_index];
    if (!c->mapped) {
        return false;
    }
    if (book->text_kind == AB_TEXT_TXT) {
        if (chapter != NULL) {
            *chapter = c->map_chapter;
        }
        if (offset != NULL) {
            *offset = c->map_offset;
        }
    } else {
        if (spine != NULL) {
            *spine = c->map_spine;
        }
    }
    return true;
}
