/* dict_json.c — see dict_json.h.
 *
 * Adapted from apps/opencode/oc_json.c. Same rules: NUL-terminated text only,
 * no allocation, and every scan is bounded by the terminator. */
#include "dict_json.h"

#include <stddef.h>

const char* dict_json_skip_ws(const char* p) {
    while (p != NULL && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
        ++p;
    }
    return p;
}

static const char* SkipString(const char* p) {
    if (*p != '"') {
        return p;
    }
    ++p;
    while (*p != '\0') {
        if (*p == '\\' && p[1] != '\0') {
            p += 2;
            continue;
        }
        if (*p == '"') {
            return p + 1;
        }
        ++p;
    }
    return p;
}

const char* dict_json_skip_value(const char* p) {
    p = dict_json_skip_ws(p);
    if (p == NULL || *p == '\0') {
        return p;
    }
    if (*p == '"') {
        return SkipString(p);
    }
    if (*p == '{' || *p == '[') {
        char open = *p;
        char close = (open == '{') ? '}' : ']';
        int depth = 0;
        while (*p != '\0') {
            if (*p == '"') {
                p = SkipString(p);
                continue;
            }
            if (*p == open) {
                ++depth;
            } else if (*p == close) {
                --depth;
                if (depth == 0) {
                    return p + 1;
                }
            }
            ++p;
        }
        return p;
    }
    while (*p != '\0' && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' &&
           *p != '\t') {
        ++p;
    }
    return p;
}

static bool ReadKey(const char* p, char* out, int cap) {
    int n = 0;
    if (*p != '"') {
        return false;
    }
    ++p;
    while (*p != '\0' && *p != '"') {
        char c = *p;
        if (c == '\\' && p[1] != '\0') {
            ++p;
            c = *p;
        }
        if (n + 1 < cap) {
            out[n++] = c;
        }
        ++p;
    }
    out[n] = '\0';
    return true;
}

static bool NameEq(const char* a, const char* b) {
    int i = 0;
    if (a == NULL || b == NULL) {
        return false;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return false;
        }
        ++i;
    }
    return a[i] == b[i];
}

const char* dict_json_member(const char* obj, const char* key) {
    const char* p;
    if (obj == NULL) {
        return NULL;
    }
    p = dict_json_skip_ws(obj);
    if (p == NULL || *p != '{') {
        return NULL;
    }
    ++p;
    while (true) {
        p = dict_json_skip_ws(p);
        if (*p == '}' || *p == '\0') {
            return NULL;
        }
        if (*p != '"') {
            return NULL;
        }
        {
            char name[56];
            if (!ReadKey(p, name, (int)sizeof(name))) {
                return NULL;
            }
            p = dict_json_skip_ws(SkipString(p));
            if (*p != ':') {
                return NULL;
            }
            p = dict_json_skip_ws(p + 1);
            if (NameEq(name, key)) {
                return p;
            }
            p = dict_json_skip_value(p);
            p = dict_json_skip_ws(p);
            if (*p == ',') {
                ++p;
                continue;
            }
            return NULL;
        }
    }
}

const char* dict_json_array_start(const char* arr) {
    const char* p = dict_json_skip_ws(arr);
    if (p == NULL || *p != '[') {
        return NULL;
    }
    ++p;
    p = dict_json_skip_ws(p);
    return p;
}

const char* dict_json_array_next(const char* item) {
    const char* p = dict_json_skip_value(item);
    p = dict_json_skip_ws(p);
    if (*p != ',') {
        return NULL;
    }
    p = dict_json_skip_ws(p + 1);
    if (*p == ']' || *p == '\0') {
        return NULL;
    }
    return p;
}

static int HexVal(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int PutUtf8(unsigned cp, char* out, int cap, int at) {
    if (cp < 0x80) {
        if (at + 1 < cap) {
            out[at++] = (char)cp;
        }
    } else if (cp < 0x800) {
        if (at + 2 < cap) {
            out[at++] = (char)(0xC0 | (cp >> 6));
            out[at++] = (char)(0x80 | (cp & 0x3F));
        }
    } else {
        if (at + 3 < cap) {
            out[at++] = (char)(0xE0 | (cp >> 12));
            out[at++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[at++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    return at;
}

bool dict_json_string(const char* value, char* out, int cap) {
    const char* p;
    int at = 0;
    if (cap <= 0) {
        return false;
    }
    out[0] = '\0';
    p = dict_json_skip_ws(value);
    if (p == NULL || *p != '"') {
        return false;
    }
    ++p;
    while (*p != '\0' && *p != '"') {
        char c = *p;
        if (c == '\\') {
            ++p;
            c = *p;
            if (c == '\0') {
                break;
            }
            switch (c) {
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'u': {
                    unsigned cp = 0;
                    int ok = 0;
                    int i;
                    for (i = 1; i <= 4; ++i) {
                        int h = HexVal(p[i]);
                        if (h < 0) {
                            ok = -1;
                            break;
                        }
                        cp = (cp << 4) | (unsigned)h;
                        ++ok;
                    }
                    if (ok == 4) {
                        p += 4;
                        if (cp >= 0xD800 && cp <= 0xDBFF && p[1] == '\\' && p[2] == 'u') {
                            unsigned lo = 0;
                            int ok2 = 0;
                            for (i = 3; i <= 6; ++i) {
                                int h = HexVal(p[i]);
                                if (h < 0) {
                                    ok2 = -1;
                                    break;
                                }
                                lo = (lo << 4) | (unsigned)h;
                                ++ok2;
                            }
                            if (ok2 == 4 && lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                p += 6;
                            }
                        }
                        at = PutUtf8(cp, out, cap, at);
                    }
                    break;
                }
                default: break;
            }
        } else {
            if (at + 1 < cap) {
                out[at++] = c;
            }
        }
        ++p;
    }
    out[at] = '\0';
    return true;
}
