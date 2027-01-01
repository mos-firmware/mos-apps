/* wiki_json.c - see wiki_json.h. Operates on NUL-terminated text only. */
#include "wiki_json.h"

#include <stddef.h>
#include <string.h>

#include "wiki_text.h"

const char* wj_skip_ws(const char* p) {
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

const char* wj_skip_value(const char* p) {
    p = wj_skip_ws(p);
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

const char* wj_member(const char* obj, const char* key) {
    if (obj == NULL) {
        return NULL;
    }
    const char* p = wj_skip_ws(obj);
    if (*p != '{') {
        return NULL;
    }
    ++p;
    while (true) {
        p = wj_skip_ws(p);
        if (*p == '}' || *p == '\0') {
            return NULL;
        }
        if (*p != '"') {
            return NULL;
        }
        char name[56];
        if (!ReadKey(p, name, sizeof(name))) {
            return NULL;
        }
        p = wj_skip_ws(SkipString(p));
        if (*p != ':') {
            return NULL;
        }
        p = wj_skip_ws(p + 1);
        if (wt_eq(name, key)) {
            return p;
        }
        p = wj_skip_value(p);
        p = wj_skip_ws(p);
        if (*p == ',') {
            ++p;
            continue;
        }
        return NULL;
    }
}

const char* wj_first_value(const char* obj) {
    if (obj == NULL) {
        return NULL;
    }
    const char* p = wj_skip_ws(obj);
    if (*p != '{') {
        return NULL;
    }
    p = wj_skip_ws(p + 1);
    if (*p == '}' || *p == '\0' || *p != '"') {
        return NULL;
    }
    p = wj_skip_ws(SkipString(p));
    if (*p != ':') {
        return NULL;
    }
    return wj_skip_ws(p + 1);
}

const char* wj_array_start(const char* arr) {
    const char* p = wj_skip_ws(arr);
    if (p == NULL || *p != '[') {
        return NULL;
    }
    p = wj_skip_ws(p + 1);
    return p;
}

const char* wj_array_next(const char* item) {
    const char* p = wj_skip_value(item);
    p = wj_skip_ws(p);
    if (*p != ',') {
        return NULL;
    }
    p = wj_skip_ws(p + 1);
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
    } else if (cp < 0x10000) {
        if (at + 3 < cap) {
            out[at++] = (char)(0xE0 | (cp >> 12));
            out[at++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[at++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (at + 4 < cap) {
        out[at++] = (char)(0xF0 | (cp >> 18));
        out[at++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[at++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[at++] = (char)(0x80 | (cp & 0x3F));
    }
    return at;
}

bool wj_string(const char* value, char* out, int cap) {
    if (cap <= 0) {
        return false;
    }
    out[0] = '\0';
    const char* p = wj_skip_ws(value);
    if (p == NULL || *p != '"') {
        return false;
    }
    ++p;
    int at = 0;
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
                    for (int i = 1; i <= 4; ++i) {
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
                            for (int i = 3; i <= 6; ++i) {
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
                    c = '\0'; /* already emitted (or invalid) */
                    break;
                }
                default: break;
            }
            if (c != '\0' && at + 1 < cap) {
                out[at++] = c;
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

bool wj_int(const char* value, long long* out) {
    const char* p = wj_skip_ws(value);
    if (p == NULL) {
        return false;
    }
    bool neg = false;
    if (*p == '-') {
        neg = true;
        ++p;
    }
    if (*p < '0' || *p > '9') {
        return false;
    }
    long long v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        ++p;
    }
    *out = neg ? -v : v;
    return true;
}
