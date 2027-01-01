/* Decimal arithmetic for the calculator. See calc_engine.h. */
#include "calc_engine.h"

#define CALC_MAX_MANT 1000000000000000LL /* 1e15, 15 significant digits */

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

static calc_num_t Norm(calc_num_t n) {
    if (n.err != CALC_OK) {
        return n;
    }
    if (n.m == 0) {
        n.e = 0;
        return n;
    }
    while (n.m > CALC_MAX_MANT || n.m < -CALC_MAX_MANT) {
        n.m /= 10;
        ++n.e;
        if (n.e > 40) {
            n.err = CALC_ERR_OVERFLOW;
            n.m = 0;
            n.e = 0;
            return n;
        }
    }
    /* Canonical form: no trailing zeroes in the mantissa. 1000 -> 1e3. */
    while ((n.m % 10) == 0 && n.e < 30) {
        n.m /= 10;
        ++n.e;
    }
    if (n.e > 30) {
        n.err = CALC_ERR_OVERFLOW;
        n.m = 0;
        n.e = 0;
        return n;
    }
    if (n.e < -30) {
        /* Below 1e-30: not representable, flush to zero like a fixed display. */
        n.m = 0;
        n.e = 0;
    }
    return n;
}

calc_num_t calc_zero(void) {
    calc_num_t n = {0, 0, CALC_OK};
    return n;
}

calc_num_t calc_from_int(int64_t value) {
    calc_num_t n = {value, 0, CALC_OK};
    return Norm(n);
}

calc_num_t calc_neg(calc_num_t value) {
    value.m = -value.m;
    return value;
}

bool calc_is_zero(calc_num_t value) {
    return value.err == CALC_OK && value.m == 0;
}

bool calc_from_text(const char* text, calc_num_t* out) {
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
                ++e; /* integer digits beyond the display precision */
            }
            /* fraction digits past 15 significant digits are dropped */
        } else if (c == '.' && !fraction) {
            fraction = true;
        } else {
            return false;
        }
    }
    if (!any) {
        return false;
    }
    calc_num_t n = {negative ? -m : m, e, CALC_OK};
    *out = Norm(n);
    return true;
}

/* Scales m by 10^d; false when the mantissa would overflow int64. */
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

static calc_num_t AddSigned(calc_num_t a, calc_num_t b) {
    calc_num_t r = {0, 0, CALC_OK};
    if (a.err != CALC_OK) {
        return a;
    }
    if (b.err != CALC_OK) {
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
        r.err = CALC_ERR_OVERFLOW;
        return r;
    }
    /* One operand is smaller by more than int64 can express: it cannot change
     * the result at display precision. */
    if (!oka) {
        return a;
    }
    if (!okb) {
        return b;
    }
    if (__builtin_add_overflow(am, bm, &r.m)) {
        r.err = CALC_ERR_OVERFLOW;
        return r;
    }
    r.e = e;
    return Norm(r);
}

calc_num_t calc_add(calc_num_t a, calc_num_t b) {
    return AddSigned(a, b);
}

calc_num_t calc_sub(calc_num_t a, calc_num_t b) {
    b.m = -b.m;
    return AddSigned(a, b);
}

calc_num_t calc_mul(calc_num_t a, calc_num_t b) {
    calc_num_t r = {0, 0, CALC_OK};
    if (a.err != CALC_OK) {
        return a;
    }
    if (b.err != CALC_OK) {
        return b;
    }
    if (a.m == 0 || b.m == 0) {
        return r;
    }
    /* Keep each mantissa at 9 digits so the product fits in int64. */
    while (a.m > 1000000000LL || a.m < -1000000000LL) {
        a.m /= 10;
        ++a.e;
    }
    while (b.m > 1000000000LL || b.m < -1000000000LL) {
        b.m /= 10;
        ++b.e;
    }
    r.m = a.m * b.m; /* |1e9 * 1e9| <= 1e18 < 9.2e18 */
    r.e = a.e + b.e;
    return Norm(r);
}

calc_num_t calc_div(calc_num_t a, calc_num_t b) {
    calc_num_t r = {0, 0, CALC_OK};
    if (a.err != CALC_OK) {
        return a;
    }
    if (b.err != CALC_OK) {
        return b;
    }
    if (b.m == 0) {
        r.err = CALC_ERR_DIVZERO;
        return r;
    }
    if (a.m == 0) {
        return r;
    }
    int32_t e = a.e - b.e;
    int64_t am = a.m;
    /* Shift the numerator up so the integer division keeps full precision. */
    while (am < 900000000000000000LL && am > -900000000000000000LL) {
        am *= 10;
        --e;
    }
    r.m = am / b.m;
    r.e = e;
    return Norm(r);
}

calc_num_t calc_scale_pow10(calc_num_t a, int32_t places) {
    if (a.err != CALC_OK || a.m == 0) {
        return a;
    }
    a.e += places;
    return Norm(a);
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

static int32_t FormatFixed(calc_num_t n, char* out, size_t cap) {
    char digits[24];
    int32_t nd = 0;
    int64_t v = n.m;
    if (v < 0) {
        v = -v;
    }
    do {
        digits[nd++] = (char)('0' + (int32_t)(v % 10));
        v /= 10;
    } while (v > 0 && nd < (int32_t)sizeof(digits));

    int32_t point = nd + n.e;
    Writer w = {out, cap, 0};
    if (n.m < 0) {
        Put(&w, '-');
    }

    /* Scientific fallback for values the fixed layout cannot show. */
    if (point > 17 || point < -7) {
        Put(&w, digits[nd - 1]);
        if (nd > 1) {
            Put(&w, '.');
            int32_t shown = 0;
            for (int32_t i = nd - 2; i >= 0 && shown < 6; --i, ++shown) {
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
    }

    /* Trim "1.500" to "1.5", "2.000" to "2". */
    if (w.at > 0 && w.out != NULL) {
        char* dot = NULL;
        for (int32_t i = 0; i < w.at; ++i) {
            if (out[i] == '.') {
                dot = out + i;
            }
        }
        if (dot != NULL) {
            int32_t end = w.at;
            while (end > 0 && out[end - 1] == '0') {
                --end;
            }
            if (end > 0 && out[end - 1] == '.') {
                --end;
            }
            w.at = end;
            if (cap > 0) {
                out[w.at] = '\0';
            }
        }
    }
    return w.at;
}

int32_t calc_to_text(calc_num_t value, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (value.err == CALC_ERR_DIVZERO) {
        CopyText(out, cap, "divide by zero");
        return StrLen(out);
    }
    if (value.err == CALC_ERR_OVERFLOW) {
        CopyText(out, cap, "overflow");
        return StrLen(out);
    }
    if (value.m == 0) {
        CopyText(out, cap, "0");
        return StrLen(out);
    }
    return FormatFixed(value, out, cap);
}
