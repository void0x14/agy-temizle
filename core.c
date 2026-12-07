#define _GNU_SOURCE
#include "agy.h"
#include <ctype.h>
#include <dirent.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *agy_base_dir(void) {
    static char base[PATH_MAX_LEN];
    if (!base[0]) {
        const char *home = getenv("HOME");
        snprintf(base, sizeof(base), "%s/.gemini/antigravity-cli", home ? home : "/tmp");
    }
    return base;
}

static bool is_uuid(const char *s) {
    if (!s || strlen(s) < UUID_LEN) return false;
    for (int i = 0; i < UUID_LEN; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return false;
        } else if (!isxdigit((unsigned char)s[i])) {
            return false;
        }
    }
    return true;
}

static bool extract_uuid(const char *s, char out[UUID_LEN + 1]) {
    size_t n = strlen(s);
    if (n < UUID_LEN) return false;
    for (size_t i = 0; i + UUID_LEN <= n; i++) {
        if (is_uuid(s + i)) {
            memcpy(out, s + i, UUID_LEN);
            out[UUID_LEN] = '\0';
            for (int j = 0; j < UUID_LEN; j++) out[j] = (char)tolower((unsigned char)out[j]);
            return true;
        }
    }
    return false;
}

static void clean_title(const char *src, char *dst, size_t cap) {
    size_t o = 0;
    bool sp = true;
    for (const char *p = src; p && *p && o + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!sp) { dst[o++] = ' '; sp = true; }
        } else {
            dst[o++] = (char)c;
            sp = false;
        }
    }
    if (o > 0 && dst[o - 1] == ' ') o--;
    dst[o] = '\0';
}

/* Fold Turkish UTF-8 letters + ASCII to lowercase for fuzzy title/OCR matching */
static void norm_tr(const char *src, char *dst, size_t cap) {
    size_t o = 0;
    bool sp = true;
    for (size_t i = 0; src[i] && o + 1 < cap; ) {
        unsigned char c = (unsigned char)src[i];
        char outc = 0;
        if (c == 0xc3 && src[i + 1]) {
            unsigned char n = (unsigned char)src[i + 1];
            if (n == 0xa7 || n == 0x87) outc = 'c';
            else if (n == 0xb6 || n == 0x96) outc = 'o';
            else if (n == 0xbc || n == 0x9c) outc = 'u';
            i += 2;
        } else if (c == 0xc4 && src[i + 1]) {
            unsigned char n = (unsigned char)src[i + 1];
            if (n == 0x9f || n == 0x9e) outc = 'g';
            else if (n == 0xb1 || n == 0xb0) outc = 'i';
            i += 2;
        } else if (c == 0xc5 && src[i + 1]) {
            unsigned char n = (unsigned char)src[i + 1];
            if (n == 0x9f || n == 0x9e) outc = 's';
            i += 2;
        } else {
            if (isalnum(c) || c == '/' || c == '-' || c == '_') outc = (char)tolower(c);
            else outc = ' ';
            i++;
        }
        if (!outc) continue;
        if (outc == ' ') {
            if (!sp) { dst[o++] = ' '; sp = true; }
        } else {
            dst[o++] = outc;
            sp = false;
        }
    }
    if (o > 0 && dst[o - 1] == ' ') o--;
    dst[o] = '\0';
}

static bool get_title_from_summaries(const char *uuid, char *dst, size_t cap) {
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/conversation_summaries.db", agy_base_dir());
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return false;
    }
    sqlite3_busy_timeout(db, 1000);
    sqlite3_stmt *st = NULL;
    bool ok = false;
    const char *sql = "SELECT COALESCE(NULLIF(title,''), preview) FROM conversation_summaries WHERE conversation_id=?";
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, uuid, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) {
            const char *t = (const char *)sqlite3_column_text(st, 0);
            if (t && t[0]) { clean_title(t, dst, cap); ok = dst[0] != '\0'; }
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return ok;
}

static uint32_t count_pending_db(const char *uuid) {
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/conversations/%s.db", agy_base_dir(), uuid);
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0;
    }
    sqlite3_busy_timeout(db, 1000);
    sqlite3_stmt *st = NULL;
    uint32_t cnt = 0;
    if (sqlite3_prepare_v2(db, "SELECT count(*) FROM steps WHERE step_type NOT IN (0,2,14,15,23,101) AND status != 5", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) cnt = (uint32_t)sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return cnt;
}

size_t agy_find_active(Session *out, size_t cap) {
    DIR *proc = opendir("/proc");
    if (!proc) return 0;

    char conv_prefix[PATH_MAX_LEN], pres_prefix[PATH_MAX_LEN];
    snprintf(conv_prefix, sizeof(conv_prefix), "%s/conversations/", agy_base_dir());
    snprintf(pres_prefix, sizeof(pres_prefix), "%s/presence/", agy_base_dir());
    size_t c_len = strlen(conv_prefix), p_len = strlen(pres_prefix);

    size_t count = 0;
    struct dirent *pe;
    while ((pe = readdir(proc)) != NULL && count < cap) {
        if (!isdigit((unsigned char)pe->d_name[0])) continue;
        char comm_path[64], comm[32] = {0};
        snprintf(comm_path, sizeof(comm_path), "/proc/%s/comm", pe->d_name);
        FILE *cf = fopen(comm_path, "r");
        if (!cf) continue;
        if (!fgets(comm, sizeof(comm), cf)) { fclose(cf); continue; }
        fclose(cf);
        if (strcmp(comm, "agy\n") != 0 && strcmp(comm, "agy") != 0) continue;

        char fd_dir_path[64];
        snprintf(fd_dir_path, sizeof(fd_dir_path), "/proc/%s/fd", pe->d_name);
        DIR *fdd = opendir(fd_dir_path);
        if (!fdd) continue;

        struct dirent *fe;
        while ((fe = readdir(fdd)) != NULL && count < cap) {
            if (!isdigit((unsigned char)fe->d_name[0])) continue;
            char lnk_path[96], target[PATH_MAX_LEN];
            snprintf(lnk_path, sizeof(lnk_path), "%s/%s", fd_dir_path, fe->d_name);
            ssize_t r = readlink(lnk_path, target, sizeof(target) - 1);
            if (r <= 0) continue;
            target[r] = '\0';

            const char *fname = NULL;
            if ((size_t)r > p_len && strncmp(target, pres_prefix, p_len) == 0) {
                const char *f = target + p_len;
                if (strlen(f) == UUID_LEN + 5 && strcmp(f + UUID_LEN, ".lock") == 0) fname = f;
            } else if ((size_t)r > c_len && strncmp(target, conv_prefix, c_len) == 0) {
                const char *f = target + c_len;
                if (strlen(f) == UUID_LEN + 3 && strcmp(f + UUID_LEN, ".db") == 0) fname = f;
            }
            if (!fname) continue;

            char uuid[UUID_LEN + 1];
            memcpy(uuid, fname, UUID_LEN);
            uuid[UUID_LEN] = '\0';

            bool dup = false;
            for (size_t i = 0; i < count; i++) {
                if (strcmp(out[i].id, uuid) == 0) { dup = true; break; }
            }
            if (dup) continue;

            memset(&out[count], 0, sizeof(Session));
            memcpy(out[count].id, uuid, UUID_LEN + 1);
            out[count].pid = (uint32_t)strtoul(pe->d_name, NULL, 10);
            out[count].is_open = 1;
            if (!get_title_from_summaries(uuid, out[count].title, TITLE_MAX))
                snprintf(out[count].title, TITLE_MAX, "%s", uuid);
            out[count].pending = count_pending_db(uuid);
            count++;
        }
        closedir(fdd);
    }
    closedir(proc);
    return count;
}

bool agy_is_image_path(const char *s) {
    if (!s || !s[0]) return false;
    const char *ext = strrchr(s, '.');
    if (!ext) return false;
    return strcasecmp(ext, ".png") == 0 || strcasecmp(ext, ".jpg") == 0 ||
           strcasecmp(ext, ".jpeg") == 0 || strcasecmp(ext, ".webp") == 0 ||
           strcasecmp(ext, ".bmp") == 0;
}

bool agy_ocr_image(const char *img_path, char *out_text, size_t cap) {
    char cmd[PATH_MAX_LEN + 128];
    snprintf(cmd, sizeof(cmd), "tesseract '%s' stdout -l tur+eng --psm 6 2>/dev/null", img_path);
    FILE *p = popen(cmd, "r");
    if (!p) return false;
    size_t n = fread(out_text, 1, cap - 1, p);
    out_text[n] = '\0';
    pclose(p);
    /* Strip [CURRENT] and leading noise lines if a better line exists */
    char *cur = strstr(out_text, "[CURRENT]");
    if (cur) {
        cur += 9;
        while (*cur == ' ' || *cur == '\t') cur++;
        memmove(out_text, cur, strlen(cur) + 1);
    }
    clean_title(out_text, out_text, cap);
    return out_text[0] != '\0';
}

/* Score how many query words (>=3 chars) appear in candidate title */
static int match_score(const char *qnorm, const char *tnorm) {
    if (!qnorm[0] || !tnorm[0]) return 0;
    if (strstr(tnorm, qnorm)) return 1000 + (int)strlen(qnorm);
    if (strstr(qnorm, tnorm) && strlen(tnorm) >= 6) return 800 + (int)strlen(tnorm);
    char copy[256];
    snprintf(copy, sizeof(copy), "%s", qnorm);
    int hits = 0, words = 0;
    char *save = NULL;
    for (char *tok = strtok_r(copy, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
        if (strlen(tok) < 3) continue;
        words++;
        if (strstr(tnorm, tok)) hits++;
    }
    return (words > 0 && hits > 0) ? (hits * 100) / words + hits * 10 : 0;
}

bool agy_lookup_session(const char *query, Session *out) {
    if (!query || !query[0]) return false;
    char qbuf[512];
    snprintf(qbuf, sizeof(qbuf), "%s", query);
    clean_title(qbuf, qbuf, sizeof(qbuf));

    /* Strip file:// prefix if dropped from desktop */
    if (strncmp(qbuf, "file://", 7) == 0) memmove(qbuf, qbuf + 7, strlen(qbuf + 7) + 1);

    if (agy_is_image_path(qbuf) && access(qbuf, R_OK) == 0) {
        char ocr[512] = {0};
        if (!agy_ocr_image(qbuf, ocr, sizeof(ocr))) return false;
        snprintf(qbuf, sizeof(qbuf), "%s", ocr);
    }

    char uuid[UUID_LEN + 1];
    if (extract_uuid(qbuf, uuid)) {
        char dbp[PATH_MAX_LEN];
        snprintf(dbp, sizeof(dbp), "%s/conversations/%s.db", agy_base_dir(), uuid);
        if (access(dbp, R_OK) != 0) return false;
        memset(out, 0, sizeof(Session));
        memcpy(out->id, uuid, UUID_LEN + 1);
        if (!get_title_from_summaries(uuid, out->title, TITLE_MAX))
            snprintf(out->title, TITLE_MAX, "%s", uuid);
        out->pending = count_pending_db(uuid);
        return true;
    }

    char qnorm[256];
    norm_tr(qbuf, qnorm, sizeof(qnorm));
    if (!qnorm[0]) return false;

    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/conversation_summaries.db", agy_base_dir());
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return false;
    }
    sqlite3_busy_timeout(db, 1000);
    sqlite3_stmt *st = NULL;
    const char *sql = "SELECT conversation_id, COALESCE(NULLIF(title,''), preview) "
                      "FROM conversation_summaries ORDER BY last_modified_time DESC";
    int best_score = 0;
    char best_id[UUID_LEN + 1] = {0};
    char best_title[TITLE_MAX] = {0};

    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *cid = (const char *)sqlite3_column_text(st, 0);
            const char *ttl = (const char *)sqlite3_column_text(st, 1);
            if (!cid || !ttl || !ttl[0]) continue;
            char tnorm[256];
            norm_tr(ttl, tnorm, sizeof(tnorm));
            int sc = match_score(qnorm, tnorm);
            if (sc > best_score) {
                best_score = sc;
                snprintf(best_id, sizeof(best_id), "%s", cid);
                clean_title(ttl, best_title, sizeof(best_title));
            }
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);

    if (best_score < 50 || !best_id[0]) return false;
    char dbp[PATH_MAX_LEN];
    snprintf(dbp, sizeof(dbp), "%s/conversations/%s.db", agy_base_dir(), best_id);
    if (access(dbp, R_OK) != 0) return false;

    memset(out, 0, sizeof(Session));
    memcpy(out->id, best_id, UUID_LEN + 1);
    memcpy(out->title, best_title, TITLE_MAX);
    out->pending = count_pending_db(best_id);
    return true;
}

static void append_stat(const char *uuid, const char *title, uint32_t cleared, uint64_t freed_tokens) {
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/agy_temizle_stats.tsv", agy_base_dir());
    FILE *f = fopen(path, "a");
    if (!f) return;
    fprintf(f, "%lld\t%s\t%u\t%llu\t%s\n",
            (long long)time(NULL), uuid, cleared, (unsigned long long)freed_tokens, title);
    fclose(f);
}

CleanResult agy_clean_session(const char *uuid) {
    CleanResult res = {0};
    snprintf(res.id, sizeof(res.id), "%s", uuid);
    if (!get_title_from_summaries(uuid, res.title, TITLE_MAX))
        snprintf(res.title, TITLE_MAX, "%s", uuid);

    /* Check if any running agy process currently holds this DB open */
    Session active[MAX_SESSIONS];
    size_t na = agy_find_active(active, MAX_SESSIONS);
    for (size_t i = 0; i < na; i++) {
        if (strcmp(active[i].id, uuid) == 0) { res.was_open = 1; break; }
    }

    char dbp[PATH_MAX_LEN];
    snprintf(dbp, sizeof(dbp), "%s/conversations/%s.db", agy_base_dir(), uuid);
    if (access(dbp, R_OK | W_OK) != 0) {
        res.err = 1;
        snprintf(res.msg, sizeof(res.msg), "Oturum veritabanı bulunamadı.");
        return res;
    }

    sqlite3 *db = NULL;
    if (sqlite3_open(dbp, &db) != SQLITE_OK) {
        res.err = 2;
        snprintf(res.msg, sizeof(res.msg), "Veritabanı açılamadı.");
        if (db) sqlite3_close(db);
        return res;
    }
    sqlite3_busy_timeout(db, 3000);

    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
        res.err = 2;
        snprintf(res.msg, sizeof(res.msg), "Veritabanı kilitli: %s", sqlite3_errmsg(db));
        sqlite3_close(db);
        return res;
    }

    /* 1. Find max step idx and allocate compact bitset */
    uint32_t max_step = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, "SELECT COALESCE(max(idx), 0) FROM steps", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) max_step = (uint32_t)sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }

    uint8_t *cleared_bits = calloc((max_step >> 3) + 1, 1);
    if (!cleared_bits) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        sqlite3_close(db);
        res.err = 2;
        snprintf(res.msg, sizeof(res.msg), "Bellek yetersiz.");
        return res;
    }

    /* Collect all step_type IN (132, 17) into bitset, and rewrite those with status != 5 */
    sqlite3_stmt *upd = NULL;
    sqlite3_prepare_v2(db, "UPDATE steps SET status=5, step_payload=? WHERE idx=?", -1, &upd, NULL);

    if (sqlite3_prepare_v2(db, "SELECT idx, status, step_payload FROM steps WHERE step_type NOT IN (0,2,14,15,23,101)", -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            uint32_t idx = (uint32_t)sqlite3_column_int(st, 0);
            int status = sqlite3_column_int(st, 1);
            if (idx <= max_step) cleared_bits[idx >> 3] |= (uint8_t)(1u << (idx & 7));
            if (status == 5) continue;
            const uint8_t *blob = sqlite3_column_blob(st, 2);
            int blen = sqlite3_column_bytes(st, 2);
            Buf nb = {0};
            if (blob && blen > 0 && pb_set_status_cleared(blob, (size_t)blen, &nb)) {
                sqlite3_reset(upd);
                sqlite3_bind_blob(upd, 1, nb.d, (int)nb.len, SQLITE_TRANSIENT);
                sqlite3_bind_int(upd, 2, (int)idx);
                if (sqlite3_step(upd) == SQLITE_DONE) res.cleared++;
            }
            buf_free(&nb);
        }
        sqlite3_finalize(st);
    }
    if (upd) sqlite3_finalize(upd);

    /* 2. Sync latest gen_metadata ChatModelRequest + token breakdown */
    if (sqlite3_prepare_v2(db, "SELECT idx, data FROM gen_metadata WHERE length(data) > 2000 ORDER BY idx DESC LIMIT 1", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            int gm_idx = sqlite3_column_int(st, 0);
            const uint8_t *blob = sqlite3_column_blob(st, 1);
            int blen = sqlite3_column_bytes(st, 1);
            Buf ngm = {0};
            uint64_t freed = 0;
            if (blob && blen > 0 && pb_clean_gen_metadata(blob, (size_t)blen, cleared_bits, max_step, &ngm, &freed)) {
                sqlite3_stmt *ugm = NULL;
                if (sqlite3_prepare_v2(db, "UPDATE gen_metadata SET data=? WHERE idx=?", -1, &ugm, NULL) == SQLITE_OK) {
                    sqlite3_bind_blob(ugm, 1, ngm.d, (int)ngm.len, SQLITE_TRANSIENT);
                    sqlite3_bind_int(ugm, 2, gm_idx);
                    sqlite3_step(ugm);
                    sqlite3_finalize(ugm);
                }
                res.freed_tokens = freed;
            }
            buf_free(&ngm);
        }
        sqlite3_finalize(st);
    }

    free(cleared_bits);

    if (res.cleared == 0 && res.freed_tokens == 0) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        sqlite3_close(db);
        res.err = 3;
        snprintf(res.msg, sizeof(res.msg), "Zaten temiz (0 tool call).");
        return res;
    }

    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
        res.err = 2;
        snprintf(res.msg, sizeof(res.msg), "Kayıt hatası: %s", sqlite3_errmsg(db));
        sqlite3_close(db);
        return res;
    }
    sqlite3_close(db);

    append_stat(uuid, res.title, res.cleared, res.freed_tokens);

    if (res.was_open) {
        snprintf(res.msg, sizeof(res.msg),
                 "%u tool call temizlendi (%.1fk token). Açık agy RAM önbelleği için /resume ile yenile.",
                 res.cleared, (double)res.freed_tokens / 1000.0);
    } else {
        snprintf(res.msg, sizeof(res.msg),
                 "%u tool call temizlendi (%.1fk token açıldı). DB korundu.",
                 res.cleared, (double)res.freed_tokens / 1000.0);
    }
    return res;
}

size_t agy_load_stats(StatEntry **out, uint64_t *tot_calls, uint64_t *tot_tokens) {
    *out = NULL;
    *tot_calls = 0;
    *tot_tokens = 0;
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/agy_temizle_stats.tsv", agy_base_dir());
    FILE *f = fopen(path, "r");
    if (!f) return 0;

    size_t n = 0, cap = 0;
    StatEntry *arr = NULL;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            StatEntry *na = realloc(arr, cap * sizeof(StatEntry));
            if (!na) break;
            arr = na;
        }
        StatEntry *e = &arr[n];
        memset(e, 0, sizeof(*e));
        char *p1 = strchr(line, '\t');
        if (!p1) continue;
        *p1++ = '\0';
        char *p2 = strchr(p1, '\t');
        if (!p2) continue;
        *p2++ = '\0';
        char *p3 = strchr(p2, '\t');
        if (!p3) continue;
        *p3++ = '\0';
        char *p4 = strchr(p3, '\t');
        if (!p4) continue;
        *p4++ = '\0';

        e->ts = strtoll(line, NULL, 10);
        snprintf(e->id, sizeof(e->id), "%s", p1);
        e->cleared = (uint32_t)strtoul(p2, NULL, 10);
        e->freed_tokens = strtoull(p3, NULL, 10);
        clean_title(p4, e->title, sizeof(e->title));
        *tot_calls += e->cleared;
        *tot_tokens += e->freed_tokens;
        n++;
    }
    fclose(f);
    *out = arr;
    return n;
}
