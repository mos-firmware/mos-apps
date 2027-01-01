/* dict_inflate.c — a compact RAW DEFLATE decoder for one entry at a time.
 *
 * Adapted from puff.c, the reference inflate implementation distributed with
 * zlib:
 *
 *   puff.c
 *   Copyright (C) 2002-2013 Mark Adler
 *   For conditions of distribution and use, see copyright notice in zlib.h.
 *
 * This adaptation removes puff's 32 KB sliding window: the dictionary entry is
 * compressed independently, so the output buffer itself is the window. It also
 * rejects any distance that reaches before the start of the entry and any write
 * past `out_cap`. The zlib license notice is retained here and in the app's
 * README/About screen.
 *
 * No libc: fixed local tables only.
 */
#include "dict_inflate.h"

#include <stddef.h>

#define MAXBITS 15
#define MAXLCODES 286
#define MAXDCODES 30
#define MAXCODES (MAXLCODES + MAXDCODES)

typedef struct {
    uint16_t count[MAXBITS + 1];
    uint16_t symbol[MAXCODES];
} Huffman;

typedef struct {
    const uint8_t* in;
    int in_len;
    int in_pos;
    uint32_t bitbuf;
    int bitcnt;
    uint8_t* out;
    int out_cap;
    int out_pos;
    Huffman lencode;
    Huffman distcode;
} State;

static int GetBits(State* s, int need) {
    uint32_t val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->in_pos >= s->in_len) {
            return -1;
        }
        val |= (uint32_t)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1u));
}

static int Build(Huffman* h, const uint8_t* lengths, int n) {
    uint16_t offs[MAXBITS + 1];
    int len;
    int sym;
    int left;

    for (len = 0; len <= MAXBITS; ++len) {
        h->count[len] = 0;
    }
    for (sym = 0; sym < n; ++sym) {
        h->count[lengths[sym]]++;
    }
    if (h->count[0] == n) {
        return 0;
    }
    left = 1;
    for (len = 1; len <= MAXBITS; ++len) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) {
            return -1; /* over-subscribed */
        }
    }
    offs[1] = 0;
    for (len = 1; len < MAXBITS; ++len) {
        offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    }
    for (sym = 0; sym < n; ++sym) {
        if (lengths[sym] != 0) {
            h->symbol[offs[lengths[sym]]++] = (uint16_t)sym;
        }
    }
    return left; /* 0 = complete, >0 = incomplete but decodable */
}

static int Decode(State* s, const Huffman* h) {
    int code = 0;
    int first = 0;
    int index = 0;
    int len;
    for (len = 1; len <= MAXBITS; ++len) {
        int bit = GetBits(s, 1);
        int count;
        if (bit < 0) {
            return -1;
        }
        code |= bit;
        count = h->count[len];
        if (code - first < count) {
            return h->symbol[index + (code - first)];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static int Stored(State* s) {
    unsigned len;
    unsigned nlen;
    unsigned i;

    /* GetBits never leaves a whole byte in the buffer, so discarding the
     * remaining bits lands on the next input byte. */
    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->in_pos + 4 > s->in_len) {
        return -1;
    }
    len = (unsigned)s->in[s->in_pos] | ((unsigned)s->in[s->in_pos + 1] << 8);
    nlen = (unsigned)s->in[s->in_pos + 2] | ((unsigned)s->in[s->in_pos + 3] << 8);
    s->in_pos += 4;
    if ((len ^ 0xFFFFu) != nlen) {
        return -1;
    }
    if (s->in_pos + (int)len > s->in_len) {
        return -1;
    }
    if (s->out_pos + (int)len > s->out_cap) {
        return -1;
    }
    for (i = 0; i < len; ++i) {
        s->out[s->out_pos++] = s->in[s->in_pos++];
    }
    return 0;
}

static int Codes(State* s) {
    static const uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
    };
    static const uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
    };
    static const uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577,
    };
    static const uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
        6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
    };

    for (;;) {
        int sym = Decode(s, &s->lencode);
        if (sym < 0) {
            return -1;
        }
        if (sym < 256) {
            if (s->out_pos >= s->out_cap) {
                return -1;
            }
            s->out[s->out_pos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            int len;
            int extra;
            int dsym;
            int dist;
            int i;
            sym -= 257;
            if (sym >= 29) {
                return -1;
            }
            len = kLenBase[sym];
            extra = kLenExtra[sym];
            if (extra > 0) {
                int v = GetBits(s, extra);
                if (v < 0) {
                    return -1;
                }
                len += v;
            }
            dsym = Decode(s, &s->distcode);
            if (dsym < 0 || dsym >= 30) {
                return -1;
            }
            dist = kDistBase[dsym];
            extra = kDistExtra[dsym];
            if (extra > 0) {
                int v = GetBits(s, extra);
                if (v < 0) {
                    return -1;
                }
                dist += v;
            }
            if (dist > s->out_pos) {
                return -1;
            }
            if (s->out_pos + len > s->out_cap) {
                return -1;
            }
            for (i = 0; i < len; ++i) {
                s->out[s->out_pos] = s->out[s->out_pos - dist];
                ++s->out_pos;
            }
        }
    }
}

static int Fixed(State* s) {
    uint8_t lengths[288];
    int i;
    for (i = 0; i < 144; ++i) {
        lengths[i] = 8;
    }
    for (; i < 256; ++i) {
        lengths[i] = 9;
    }
    for (; i < 280; ++i) {
        lengths[i] = 7;
    }
    for (; i < 288; ++i) {
        lengths[i] = 8;
    }
    if (Build(&s->lencode, lengths, 288) < 0) {
        return -1;
    }
    for (i = 0; i < 30; ++i) {
        lengths[i] = 5;
    }
    if (Build(&s->distcode, lengths, 30) < 0) {
        return -1;
    }
    return Codes(s);
}

static int Dynamic(State* s) {
    static const uint8_t kOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15,
    };
    uint8_t lengths[MAXCODES];
    Huffman codecode;
    int hlit;
    int hdist;
    int hclen;
    int i;
    int n;

    hlit = GetBits(s, 5);
    if (hlit < 0) {
        return -1;
    }
    hlit += 257;
    hdist = GetBits(s, 5);
    if (hdist < 0) {
        return -1;
    }
    hdist += 1;
    hclen = GetBits(s, 4);
    if (hclen < 0) {
        return -1;
    }
    hclen += 4;
    /* 5-bit fields allow 288/32; anything above the code space would run
     * past lengths[] (puff.c makes the same check). */
    if (hlit > MAXLCODES || hdist > MAXDCODES) {
        return -1;
    }
    for (i = 0; i < 19; ++i) {
        lengths[i] = 0;
    }
    for (i = 0; i < hclen; ++i) {
        int v = GetBits(s, 3);
        if (v < 0) {
            return -1;
        }
        lengths[kOrder[i]] = (uint8_t)v;
    }
    if (Build(&codecode, lengths, 19) < 0) {
        return -1;
    }
    n = 0;
    while (n < hlit + hdist) {
        int sym = Decode(s, &codecode);
        if (sym < 0) {
            return -1;
        }
        if (sym < 16) {
            lengths[n++] = (uint8_t)sym;
        } else if (sym == 16) {
            int prev;
            int rep;
            if (n == 0) {
                return -1;
            }
            prev = lengths[n - 1];
            rep = GetBits(s, 2);
            if (rep < 0) {
                return -1;
            }
            rep += 3;
            if (n + rep > hlit + hdist) {
                return -1;
            }
            while (rep-- > 0) {
                lengths[n++] = (uint8_t)prev;
            }
        } else if (sym == 17) {
            int rep = GetBits(s, 3);
            if (rep < 0) {
                return -1;
            }
            rep += 3;
            if (n + rep > hlit + hdist) {
                return -1;
            }
            while (rep-- > 0) {
                lengths[n++] = 0;
            }
        } else if (sym == 18) {
            int rep = GetBits(s, 7);
            if (rep < 0) {
                return -1;
            }
            rep += 11;
            if (n + rep > hlit + hdist) {
                return -1;
            }
            while (rep-- > 0) {
                lengths[n++] = 0;
            }
        } else {
            return -1;
        }
    }
    if (Build(&s->lencode, lengths, hlit) < 0) {
        return -1;
    }
    if (Build(&s->distcode, lengths + hlit, hdist) < 0) {
        return -1;
    }
    return Codes(s);
}

int dict_inflate(const uint8_t* in, int in_len, uint8_t* out, int out_cap) {
    State state;
    int final;

    if (in == NULL || out == NULL || in_len <= 0 || out_cap <= 0) {
        return -1;
    }
    state.in = in;
    state.in_len = in_len;
    state.in_pos = 0;
    state.bitbuf = 0;
    state.bitcnt = 0;
    state.out = out;
    state.out_cap = out_cap;
    state.out_pos = 0;

    for (;;) {
        int type;
        int rc;
        final = GetBits(&state, 1);
        if (final < 0) {
            return -1;
        }
        type = GetBits(&state, 2);
        if (type < 0) {
            return -1;
        }
        if (type == 0) {
            rc = Stored(&state);
        } else if (type == 1) {
            rc = Fixed(&state);
        } else if (type == 2) {
            rc = Dynamic(&state);
        } else {
            return -1;
        }
        if (rc < 0) {
            return -1;
        }
        if (final != 0) {
            break;
        }
    }
    return state.out_pos;
}
