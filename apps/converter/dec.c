/* Decimal helpers for the converter. See dec.h. */
#include "dec.h"

#define DEC_MAX_MANT 1000000000000000LL

static int32_t StrLen(const char* s) {
    int32_t n = 0;
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

static void CopyText(char* out, size_t cap, const char* text) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (text[i] != '\0' && i + 1 < cap) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

static dec_t Norm(dec_t n) {
    if (n.err != DEC_OK) {
        return n;
    }
    if (n.m == 0) {
        n.e = 0;
        return n;
    }
    while (n.m > DEC_MAX_MANT || n.m < -DEC_MAX_MANT) {
        n.m /= 10;
        ++n.e;
        if (n.e > 40) {
            n.err = DEC_ERR_OVERFLOW;
            n.m = 0;
            n.e = 0;
            return n;
        }
    }
    while ((n.m % 10) == 0 && n.e < 30) {
        n.m /= 10;
        ++n.e;
    }
    if (n.e > 30) {
        n.err = DEC_ERR_OVERFLOW;
        n.m = 0;
        n.e = 0;
        return n;
    }
    if (n.e < -30) {
        n.m = 0;
        n.e = 0;
    }
    return n;
}

dec_t dec_zero(void) {
    dec_t n = {0, 0, DEC_OK};
    return n;
}

dec_t dec_from_int(int64_t value) {
    dec_t n = {value, 0, DEC_OK};
    return Norm(n);
}

bool dec_from_text(const char* text, dec_t* out) {
    if (text == NULL || out == NULL) {
        return false;
    }
    int64_t m = 0;
    int32_t e = 0;
    int32_t digits = 0;
    bool negative = false;
    bool fraction = false;
    bool any = false;
    const char* p = text;
    if (*p == '-') {
        negative = true;
        ++p;
    } else if (*p == '+') {
        ++p;
    }
    while (*p != '\0') {
        char c = *p++;
        if (c >= '0' && c <= '9') {
            any = true;
            if (digits < 15) {
                m = m * 10 + (c - '0');
                ++digits;
                if (fraction) {
                    --e;
                }
            } else if (!fraction) {
                ++e;
            }
        } else if (c == '.' && !fraction) {
            fraction = true;
        } else {
            return false;
        }
    }
    if (!any) {
        return false;
    }
    dec_t n = {negative ? -m : m, e, DEC_OK};
    *out = Norm(n);
    return true;
}

static bool ScaleMantissa(int64_t m, int32_t d, int64_t* out) {
    while (d > 0) {
        if (m > 900000000000000000LL || m < -900000000000000000LL) {
            return false;
        }
        m *= 10;
        --d;
    }
    *out = m;
    return true;
}

static dec_t AddSigned(dec_t a, dec_t b) {
    dec_t r = {0, 0, DEC_OK};
    if (a.err != DEC_OK) {
        return a;
    }
    if (b.err != DEC_OK) {
        return b;
    }
    if (b.m == 0) {
        return a;
    }
    if (a.m == 0) {
        return b;
    }
    int32_t e = a.e < b.e ? a.e : b.e;
    int64_t am = 0;
    int64_t bm = 0;
    bool oka = ScaleMantissa(a.m, a.e - e, &am);
    bool okb = ScaleMantissa(b.m, b.e - e, &bm);
    if (!oka && !okb) {
        r.err = DEC_ERR_OVERFLOW;
        return r;
    }
    if (!oka) {
        return a;
    }
    if (!okb) {
        return b;
    }
    if (__builtin_add_overflow(am, bm, &r.m)) {
        r.err = DEC_ERR_OVERFLOW;
        return r;
    }
    r.e = e;
    return Norm(r);
}

dec_t dec_add(dec_t a, dec_t b) {
    return AddSigned(a, b);
}

dec_t dec_sub(dec_t a, dec_t b) {
    b.m = -b.m;
    return AddSigned(a, b);
}

static dec_t MulInt(dec_t a, int64_t factor) {
    dec_t r = {0, 0, DEC_OK};
    if (a.err != DEC_OK) {
        return a;
    }
    if (a.m == 0 || factor == 0) {
        return r;
    }
    /* Multiply the full mantissa and factor exactly. Factors such as GiB's
     * 1073741824 must not be shortened; a product outside int64 is reported
     * as overflow instead of silently losing digits. */
    int64_t product = 0;
    if (__builtin_mul_overflow(a.m, factor, &product)) {
        r.err = DEC_ERR_OVERFLOW;
        return r;
    }
    r.m = product;
    r.e = a.e;
    return Norm(r);
}

static dec_t DivInt(dec_t a, int64_t divisor) {
    dec_t r = {0, 0, DEC_OK};
    if (a.err != DEC_OK) {
        return a;
    }
    if (divisor == 0) {
        r.err = DEC_ERR_DIVZERO;
        return r;
    }
    if (a.m == 0) {
        return r;
    }
    int32_t e = a.e;
    int64_t am = a.m;
    while (am < 900000000000000000LL && am > -900000000000000000LL) {
        am *= 10;
        --e;
    }
    r.m = am / divisor;
    r.e = e;
    return Norm(r);
}

dec_t dec_mul_div(dec_t a, int64_t num, int64_t den) {
    if (den == 0) {
        dec_t r = {0, 0, DEC_ERR_DIVZERO};
        return r;
    }
    return DivInt(MulInt(a, num), den);
}

bool dec_is_zero(dec_t value) {
    return value.err == DEC_OK && value.m == 0;
}

/* --------------------------------------------------------------- format */

typedef struct {
    char* out;
    size_t cap;
    int32_t at;
} Writer;

static void Put(Writer* w, char c) {
    if (w->cap > 0 && w->at < (int32_t)w->cap - 1) {
        w->out[w->at++] = c;
        w->out[w->at] = '\0';
    }
}

static void TrimZeros(Writer* w) {
    if (w->out == NULL || w->at == 0) {
        return;
    }
    char* dot = NULL;
    for (int32_t i = 0; i < w->at; ++i) {
        if (w->out[i] == '.') {
            dot = w->out + i;
        }
    }
    if (dot == NULL) {
        return;
    }
    int32_t end = w->at;
    while (end > 0 && w->out[end - 1] == '0') {
        --end;
    }
    if (end > 0 && w->out[end - 1] == '.') {
        --end;
    }
    w->at = end;
    if (w->cap > 0) {
        w->out[w->at] = '\0';
    }
}

int32_t dec_to_text(dec_t value, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (value.err == DEC_ERR_DIVZERO) {
        CopyText(out, cap, "divide by zero");
        return StrLen(out);
    }
    if (value.err == DEC_ERR_OVERFLOW) {
        CopyText(out, cap, "overflow");
        return StrLen(out);
    }
    if (value.m == 0) {
        CopyText(out, cap, "0");
        return StrLen(out);
    }

    char digits[24];
    int32_t nd = 0;
    int64_t v = value.m < 0 ? -value.m : value.m;
    do {
        digits[nd++] = (char)('0' + (int32_t)(v % 10));
        v /= 10;
    } while (v > 0 && nd < (int32_t)sizeof(digits));

    const int32_t point = nd + value.e;
    Writer w = {out, cap, 0};
    if (value.m < 0) {
        Put(&w, '-');
    }

    if (point > 15 || point < -7) {
        Put(&w, digits[nd - 1]);
        if (nd > 1) {
            Put(&w, '.');
            int32_t shown = 0;
            for (int32_t i = nd - 2; i >= 0 && shown < 5; --i, ++shown) {
                Put(&w, digits[i]);
            }
        }
        Put(&w, 'e');
        int32_t exp = point - 1;
        if (exp < 0) {
            Put(&w, '-');
            exp = -exp;
        } else {
            Put(&w, '+');
        }
        char eDigits[8];
        int32_t ne = 0;
        do {
            eDigits[ne++] = (char)('0' + exp % 10);
            exp /= 10;
        } while (exp > 0);
        while (ne > 0) {
            Put(&w, eDigits[--ne]);
        }
        return w.at;
    }

    if (point <= 0) {
        Put(&w, '0');
        Put(&w, '.');
        for (int32_t i = 0; i < -point; ++i) {
            Put(&w, '0');
        }
        for (int32_t i = nd - 1; i >= 0; --i) {
            Put(&w, digits[i]);
        }
    } else {
        int32_t integer_digits = point < nd ? point : nd;
        for (int32_t i = 0; i < integer_digits; ++i) {
            Put(&w, digits[nd - 1 - i]);
        }
        for (int32_t i = nd; i < point; ++i) {
            Put(&w, '0');
        }
        if (point < nd) {
            Put(&w, '.');
            for (int32_t i = nd - 1 - point; i >= 0; --i) {
                Put(&w, digits[i]);
            }
        }
        TrimZeros(&w);
    }
    return w.at;
}
