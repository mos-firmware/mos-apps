/* dict_util.c — freestanding string helpers. */
#include "dict_util.h"

int dict_len(const char* s) {
    int n = 0;
    if (s == NULL) {
        return 0;
    }
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

void dict_copy(char* dst, int cap, const char* src) {
    int i = 0;
    if (dst == NULL || cap <= 0) {
        return;
    }
    if (src != NULL) {
        while (src[i] != '\0' && i < cap - 1) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

void dict_append(char* dst, int cap, const char* src) {
    int n;
    if (dst == NULL || cap <= 0 || src == NULL) {
        return;
    }
    n = dict_len(dst);
    if (n >= cap - 1) {
        return;
    }
    dict_copy(dst + n, cap - n, src);
}

bool dict_eq(const char* a, const char* b) {
    int i = 0;
    if (a == NULL || b == NULL) {
        return a == b;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return false;
        }
        ++i;
    }
    return a[i] == b[i];
}

bool dict_contains(const char* s, const char* needle) {
    int i;
    if (s == NULL || needle == NULL) {
        return false;
    }
    if (needle[0] == '\0') {
        return true;
    }
    for (i = 0; s[i] != '\0'; ++i) {
        int k = 0;
        while (s[i + k] != '\0' && needle[k] != '\0' && s[i + k] == needle[k]) {
            ++k;
        }
        if (needle[k] == '\0') {
            return true;
        }
    }
    return false;
}

bool dict_starts_with(const char* s, const char* prefix) {
    int i = 0;
    if (s == NULL || prefix == NULL) {
        return false;
    }
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) {
            return false;
        }
        ++i;
    }
    return true;
}

static bool IsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

void dict_trim(char* s) {
    int start = 0;
    int end;
    int i = 0;
    if (s == NULL) {
        return;
    }
    while (s[start] != '\0' && IsSpace(s[start])) {
        ++start;
    }
    end = start;
    while (s[end] != '\0') {
        ++end;
    }
    while (end > start && IsSpace(s[end - 1])) {
        --end;
    }
    if (start > 0) {
        while (s[start + i] != '\0') {
            s[i] = s[start + i];
            ++i;
        }
    }
    s[end - start] = '\0';
}

void dict_lower(char* s) {
    int i;
    if (s == NULL) {
        return;
    }
    for (i = 0; s[i] != '\0'; ++i) {
        if (s[i] >= 'A' && s[i] <= 'Z') {
            s[i] = (char)(s[i] - 'A' + 'a');
        }
    }
}

void dict_upper(char* s) {
    int i;
    if (s == NULL) {
        return;
    }
    for (i = 0; s[i] != '\0'; ++i) {
        if (s[i] >= 'a' && s[i] <= 'z') {
            s[i] = (char)(s[i] - 'a' + 'A');
        }
    }
}

void dict_itoa(long long value, char* out) {
    char tmp[24];
    int n = 0;
    int at = 0;
    unsigned long long v;
    if (out == NULL) {
        return;
    }
    if (value < 0) {
        out[at++] = '-';
        v = (unsigned long long)(-(value + 1)) + 1ull;
    } else {
        v = (unsigned long long)value;
    }
    if (v == 0) {
        out[at++] = '0';
        out[at] = '\0';
        return;
    }
    while (v > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (int)(v % 10ull));
        v /= 10ull;
    }
    while (n > 0) {
        out[at++] = tmp[--n];
    }
    out[at] = '\0';
}

bool dict_normalize_word(const char* in, char* out, int cap, char* err, int err_cap) {
    char tmp[96];
    int i;
    int at = 0;
    bool seen_space = false;

    if (err != NULL && err_cap > 0) {
        err[0] = '\0';
    }
    if (out == NULL || cap <= 0) {
        return false;
    }
    out[0] = '\0';
    dict_copy(tmp, (int)sizeof(tmp), in);
    dict_trim(tmp);
    if (tmp[0] == '\0') {
        dict_copy(err, err_cap, "Type a word first.");
        return false;
    }
    for (i = 0; tmp[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)tmp[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            seen_space = true;
            continue;
        }
        if (seen_space) {
            dict_copy(err, err_cap, "One word at a time, please.");
            out[0] = '\0';
            return false;
        }
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c - 'A' + 'a');
        }
        if (!((c >= 'a' && c <= 'z') || c == '\'' || c == '-')) {
            dict_copy(err, err_cap, "Use letters, apostrophes or hyphens only.");
            out[0] = '\0';
            return false;
        }
        if (at >= cap - 1) {
            dict_copy(err, err_cap, "That word is too long.");
            out[0] = '\0';
            return false;
        }
        out[at++] = (char)c;
    }
    out[at] = '\0';
    if (at == 0) {
        dict_copy(err, err_cap, "Type a word first.");
        return false;
    }
    return true;
}
