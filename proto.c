#include "agy.h"
#include <stdlib.h>
#include <string.h>

static bool buf_grow(Buf *b, size_t need) {
    if (b->len + need <= b->cap) return true;
    size_t ncap = b->cap ? b->cap * 2 : 256;
    while (ncap < b->len + need) ncap *= 2;
    uint8_t *nd = realloc(b->d, ncap);
    if (!nd) return false;
    b->d = nd;
    b->cap = ncap;
    return true;
}

static bool buf_put(Buf *b, const uint8_t *p, size_t n) {
    if (!buf_grow(b, n)) return false;
    memcpy(b->d + b->len, p, n);
    b->len += n;
    return true;
}

static bool buf_put_varint(Buf *b, uint64_t v) {
    uint8_t tmp[10];
    size_t n = 0;
    do {
        uint8_t byte = (uint8_t)(v & 0x7f);
        v >>= 7;
        if (v) byte |= 0x80;
        tmp[n++] = byte;
    } while (v);
    return buf_put(b, tmp, n);
}

static bool buf_put_bytes_field(Buf *b, uint32_t fnum, const uint8_t *p, size_t n) {
    return buf_put_varint(b, ((uint64_t)fnum << 3) | 2) &&
           buf_put_varint(b, n) &&
           buf_put(b, p, n);
}

static bool buf_put_varint_field(Buf *b, uint32_t fnum, uint64_t v) {
    return buf_put_varint(b, ((uint64_t)fnum << 3) | 0) &&
           buf_put_varint(b, v);
}

void buf_free(Buf *b) {
    free(b->d);
    b->d = NULL;
    b->len = b->cap = 0;
}

static bool read_varint(const uint8_t *p, size_t len, size_t *pos, uint64_t *out) {
    uint64_t v = 0;
    unsigned shift = 0;
    while (*pos < len && shift < 64) {
        uint8_t b = p[(*pos)++];
        v |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) { *out = v; return true; }
        shift += 7;
    }
    return false;
}

typedef struct {
    uint32_t fnum;
    uint8_t wt;
    uint64_t u64;
    const uint8_t *bytes;
    size_t blen;
    const uint8_t *raw;
    size_t rlen;
} Field;

static bool next_field(const uint8_t *p, size_t len, size_t *pos, Field *f) {
    if (*pos >= len) return false;
    size_t start = *pos;
    uint64_t tag = 0;
    if (!read_varint(p, len, pos, &tag)) return false;
    f->fnum = (uint32_t)(tag >> 3);
    f->wt = (uint8_t)(tag & 7);
    f->u64 = 0;
    f->bytes = NULL;
    f->blen = 0;
    if (f->wt == 0) {
        if (!read_varint(p, len, pos, &f->u64)) return false;
    } else if (f->wt == 1) {
        if (*pos + 8 > len) return false;
        *pos += 8;
    } else if (f->wt == 2) {
        uint64_t ln = 0;
        if (!read_varint(p, len, pos, &ln) || *pos + ln > len) return false;
        f->bytes = p + *pos;
        f->blen = (size_t)ln;
        *pos += (size_t)ln;
    } else if (f->wt == 5) {
        if (*pos + 4 > len) return false;
        *pos += 4;
    } else {
        return false;
    }
    f->raw = p + start;
    f->rlen = *pos - start;
    return true;
}

static inline bool bit_has(const uint8_t *bits, uint32_t max_step, uint64_t idx) {
    return idx <= max_step && ((bits[idx >> 3] >> (idx & 7)) & 1);
}

bool pb_set_status_cleared(const uint8_t *in, size_t len, Buf *out) {
    size_t pos = 0;
    bool found = false;
    Field f;
    while (next_field(in, len, &pos, &f)) {
        if (f.fnum == 4 && f.wt == 0) {
            if (!buf_put_varint_field(out, 4, 5)) return false;
            found = true;
        } else {
            if (!buf_put(out, f.raw, f.rlen)) return false;
        }
    }
    if (!found && !buf_put_varint_field(out, 4, 5)) return false;
    return true;
}

static int64_t parse_label_step_idx(const uint8_t *s, size_t n) {
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i >= n || s[i] < '0' || s[i] > '9') return -1;
    int64_t v = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i++] - '0');
    }
    return (i < n && s[i] == ':') ? v : -1;
}

static bool label_is_tool(const uint8_t *s, size_t n, const uint8_t *cleared_bits, uint32_t max_step) {
    int64_t sidx = parse_label_step_idx(s, n);
    if (sidx >= 0 && bit_has(cleared_bits, max_step, (uint64_t)sidx)) return true;
    const char *needle = "CHAT_MESSAGE_SOURCE_TOOL";
    size_t nl = 24;
    if (n >= nl) {
        for (size_t i = 0; i + nl <= n; i++) {
            if (memcmp(s + i, needle, nl) == 0) return true;
        }
    }
    return false;
}

static bool rewrite_cat7(const uint8_t *in, size_t len,
                         const uint8_t *cleared_bits, uint32_t max_step,
                         Buf *out, uint64_t *cat_removed) {
    Buf tmp = {0};
    size_t pos = 0;
    Field f;
    uint64_t rem = 0;
    while (next_field(in, len, &pos, &f)) {
        if (f.fnum == 5 && f.wt == 2) {
            size_t ip = 0;
            Field inf;
            const uint8_t *lbl = NULL;
            size_t llen = 0;
            uint64_t tok = 0;
            while (next_field(f.bytes, f.blen, &ip, &inf)) {
                if (inf.fnum == 1 && inf.wt == 2) { lbl = inf.bytes; llen = inf.blen; }
                else if (inf.fnum == 3 && inf.wt == 0) tok = inf.u64;
            }
            if (lbl && label_is_tool(lbl, llen, cleared_bits, max_step)) {
                rem += tok;
                continue;
            }
        }
        if (!buf_put(&tmp, f.raw, f.rlen)) { buf_free(&tmp); return false; }
    }
    pos = 0;
    while (next_field(tmp.d, tmp.len, &pos, &f)) {
        if (f.fnum == 4 && f.wt == 0) {
            uint64_t nv = f.u64 > rem ? f.u64 - rem : 0;
            if (!buf_put_varint_field(out, 4, nv)) { buf_free(&tmp); return false; }
        } else {
            if (!buf_put(out, f.raw, f.rlen)) { buf_free(&tmp); return false; }
        }
    }
    buf_free(&tmp);
    *cat_removed = rem;
    return true;
}

static bool rewrite_f1_9_10(const uint8_t *in, size_t len,
                            const uint8_t *cleared_bits, uint32_t max_step,
                            Buf *out, uint64_t *removed_tok) {
    Buf new_f3 = {0}, tmp_f3 = {0};
    size_t pos = 0;
    Field f;
    uint64_t rem = 0;

    while (next_field(in, len, &pos, &f)) {
        if (f.fnum == 3 && f.wt == 2) {
            size_t bp = 0;
            Field bf;
            while (next_field(f.bytes, f.blen, &bp, &bf)) {
                if (bf.fnum == 1 && bf.wt == 2) {
                    size_t cp = 0;
                    Field cf;
                    uint64_t cat = 0;
                    while (next_field(bf.bytes, bf.blen, &cp, &cf))
                        if (cf.fnum == 2 && cf.wt == 0) cat = cf.u64;
                    if (cat == 7) {
                        Buf c7 = {0};
                        uint64_t crem = 0;
                        if (!rewrite_cat7(bf.bytes, bf.blen, cleared_bits, max_step, &c7, &crem) ||
                            !buf_put_bytes_field(&tmp_f3, 1, c7.d, c7.len)) {
                            buf_free(&c7); buf_free(&tmp_f3); return false;
                        }
                        buf_free(&c7);
                        rem += crem;
                        continue;
                    }
                }
                if (!buf_put(&tmp_f3, bf.raw, bf.rlen)) { buf_free(&tmp_f3); return false; }
            }
            bp = 0;
            while (next_field(tmp_f3.d, tmp_f3.len, &bp, &bf)) {
                if (bf.fnum == 2 && bf.wt == 0) {
                    uint64_t nv = bf.u64 > rem ? bf.u64 - rem : 0;
                    if (!buf_put_varint_field(&new_f3, 2, nv)) { buf_free(&tmp_f3); buf_free(&new_f3); return false; }
                } else {
                    if (!buf_put(&new_f3, bf.raw, bf.rlen)) { buf_free(&tmp_f3); buf_free(&new_f3); return false; }
                }
            }
            buf_free(&tmp_f3);
        }
    }

    pos = 0;
    while (next_field(in, len, &pos, &f)) {
        if (f.fnum == 1 && f.wt == 0) {
            uint64_t nv = f.u64 > rem ? f.u64 - rem : 0;
            if (!buf_put_varint_field(out, 1, nv)) { buf_free(&new_f3); return false; }
        } else if (f.fnum == 3 && f.wt == 2 && new_f3.len > 0) {
            if (!buf_put_bytes_field(out, 3, new_f3.d, new_f3.len)) { buf_free(&new_f3); return false; }
        } else {
            if (!buf_put(out, f.raw, f.rlen)) { buf_free(&new_f3); return false; }
        }
    }
    buf_free(&new_f3);
    *removed_tok = rem;
    return true;
}

static bool rewrite_chat_request(const uint8_t *in, size_t len,
                                 const uint8_t *cleared_bits, uint32_t max_step,
                                 Buf *out, uint64_t *freed_tokens) {
    size_t pos = 0;
    Field f;
    while (next_field(in, len, &pos, &f)) {
        if (f.fnum == 2 && f.wt == 2) {
            size_t mp = 0;
            Field mf;
            uint64_t role = 0, sidx = UINT64_MAX;
            bool has_tc = false;
            while (next_field(f.bytes, f.blen, &mp, &mf)) {
                if (mf.fnum == 2 && mf.wt == 0) role = mf.u64;
                else if (mf.fnum == 18 && mf.wt == 0) sidx = mf.u64;
                else if (mf.fnum == 6) has_tc = true;
            }
            if (role == 4 || (sidx != UINT64_MAX && bit_has(cleared_bits, max_step, sidx)))
                continue;
            if (has_tc) {
                Buf m = {0};
                bool has_content = false;
                mp = 0;
                while (next_field(f.bytes, f.blen, &mp, &mf)) {
                    if (mf.fnum == 6) continue;
                    if (mf.fnum == 3 || mf.fnum == 11 || mf.fnum == 20) has_content = true;
                    if (!buf_put(&m, mf.raw, mf.rlen)) { buf_free(&m); return false; }
                }
                if (has_content && !buf_put_bytes_field(out, 2, m.d, m.len)) {
                    buf_free(&m); return false;
                }
                buf_free(&m);
                continue;
            }
        } else if (f.fnum == 9 && f.wt == 2) {
            Buf f9 = {0};
            size_t sp = 0;
            Field sf;
            while (next_field(f.bytes, f.blen, &sp, &sf)) {
                if (sf.fnum == 10 && sf.wt == 2) {
                    Buf f10 = {0};
                    uint64_t rem = 0;
                    if (!rewrite_f1_9_10(sf.bytes, sf.blen, cleared_bits, max_step, &f10, &rem) ||
                        !buf_put_bytes_field(&f9, 10, f10.d, f10.len)) {
                        buf_free(&f10); buf_free(&f9); return false;
                    }
                    buf_free(&f10);
                    *freed_tokens += rem;
                } else {
                    if (!buf_put(&f9, sf.raw, sf.rlen)) { buf_free(&f9); return false; }
                }
            }
            if (!buf_put_bytes_field(out, 9, f9.d, f9.len)) { buf_free(&f9); return false; }
            buf_free(&f9);
            continue;
        }
        if (!buf_put(out, f.raw, f.rlen)) return false;
    }
    return true;
}

bool pb_clean_gen_metadata(const uint8_t *in, size_t len,
                           const uint8_t *cleared_bits, uint32_t max_step,
                           Buf *out, uint64_t *freed_tokens) {
    *freed_tokens = 0;
    size_t pos = 0;
    Field f;
    while (next_field(in, len, &pos, &f)) {
        if (f.fnum == 1 && f.wt == 2 && f.blen > 2000) {
            Buf req = {0};
            if (!rewrite_chat_request(f.bytes, f.blen, cleared_bits, max_step, &req, freed_tokens) ||
                !buf_put_bytes_field(out, 1, req.d, req.len)) {
                buf_free(&req); return false;
            }
            buf_free(&req);
        } else {
            if (!buf_put(out, f.raw, f.rlen)) return false;
        }
    }
    return true;
}
