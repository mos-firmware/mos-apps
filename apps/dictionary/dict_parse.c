/* dict_parse.c — Free Dictionary API shape to the app model.
 *
 * Response: [ { word, phonetic, phonetics:[{text,audio}],
 *               meanings:[{partOfSpeech, definitions:[{definition,example}]}] } ]
 *
 * We copy the first DICT_MAX_ENTRIES entries, DICT_MAX_MEANINGS meanings per
 * entry and DICT_MAX_DEFS definitions per meaning. The UI only needs enough
 * to be useful on one e-ink screen, and fixed buffers keep the app allocation
 * free. Missing/extra fields are ignored. */
#include "dict_parse.h"

#include "dict_json.h"
#include "dict_util.h"

static void CopyMemberString(const char* obj, const char* key, char* out, int cap) {
    const char* value = dict_json_member(obj, key);
    out[0] = '\0';
    if (value != NULL) {
        dict_json_string(value, out, cap);
    }
}

static void ParsePhonetics(const char* obj, dict_entry_t* entry) {
    const char* arr = dict_json_member(obj, "phonetics");
    const char* item;
    bool have_text = entry->phonetic[0] != '\0';

    if (arr == NULL) {
        return;
    }
    item = dict_json_array_start(arr);
    while (item != NULL && *item != '\0' && *item != ']') {
        if (*item == '{') {
            char text[DICT_PHONETIC_CAP];
            char audio[DICT_AUDIO_CAP];
            CopyMemberString(item, "text", text, (int)sizeof(text));
            CopyMemberString(item, "audio", audio, (int)sizeof(audio));
            if (!have_text && text[0] != '\0') {
                dict_copy(entry->phonetic, (int)sizeof(entry->phonetic), text);
                have_text = true;
            }
            if (entry->audio[0] == '\0' && audio[0] != '\0') {
                dict_copy(entry->audio, (int)sizeof(entry->audio), audio);
            }
        }
        item = dict_json_array_next(item);
    }
}

static void ParseMeanings(const char* obj, dict_entry_t* entry) {
    const char* arr = dict_json_member(obj, "meanings");
    const char* meaning;
    int mc = 0;

    if (arr == NULL) {
        return;
    }
    meaning = dict_json_array_start(arr);
    while (meaning != NULL && *meaning != '\0' && *meaning != ']' && mc < DICT_MAX_MEANINGS) {
        if (*meaning == '{') {
            dict_meaning_t* out = &entry->meanings[mc];
            const char* defs;
            const char* def;
            int dc = 0;

            CopyMemberString(meaning, "partOfSpeech", out->pos, (int)sizeof(out->pos));
            if (out->pos[0] == '\0') {
                dict_copy(out->pos, (int)sizeof(out->pos), "other");
            }
            defs = dict_json_member(meaning, "definitions");
            def = (defs != NULL) ? dict_json_array_start(defs) : NULL;
            while (def != NULL && *def != '\0' && *def != ']' && dc < DICT_MAX_DEFS) {
                if (*def == '{') {
                    CopyMemberString(def, "definition", out->defs[dc].text,
                                     (int)sizeof(out->defs[dc].text));
                    CopyMemberString(def, "example", out->defs[dc].example,
                                     (int)sizeof(out->defs[dc].example));
                    if (out->defs[dc].text[0] != '\0') {
                        ++dc;
                    }
                }
                def = dict_json_array_next(def);
            }
            out->def_count = dc;
            if (dc > 0) {
                ++mc;
            }
        }
        meaning = dict_json_array_next(meaning);
    }
    entry->meaning_count = mc;
}

static void ClearResult(dict_result_t* out) {
    unsigned i;
    for (i = 0; i < sizeof(*out); ++i) {
        ((char*)out)[i] = 0;
    }
}

int dict_parse(const char* json, dict_result_t* out) {
    const char* item;
    int count = 0;

    if (out == NULL) {
        return 0;
    }
    ClearResult(out);
    if (json == NULL) {
        return 0;
    }
    item = dict_json_array_start(json);
    if (item == NULL) {
        return 0;
    }
    while (item != NULL && *item != '\0' && *item != ']' && count < DICT_MAX_ENTRIES) {
        if (*item == '{') {
            dict_entry_t* entry = &out->entries[count];
            CopyMemberString(item, "word", entry->word, (int)sizeof(entry->word));
            CopyMemberString(item, "phonetic", entry->phonetic,
                             (int)sizeof(entry->phonetic));
            ParsePhonetics(item, entry);
            ParseMeanings(item, entry);
            /* A truncated body can yield an empty object. Do not treat that as
             * a result: an entry with no senses is not useful and would hide
             * the "unexpected response" state. */
            if (entry->meaning_count > 0) {
                ++count;
            }
        }
        item = dict_json_array_next(item);
    }
    out->count = count;
    return count;
}
