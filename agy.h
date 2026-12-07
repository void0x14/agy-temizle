#ifndef AGY_H
#define AGY_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define UUID_LEN 36
#define TITLE_MAX 160
#define PATH_MAX_LEN 512
#define MAX_SESSIONS 64

typedef struct {
    uint8_t *d;
    size_t len;
    size_t cap;
} Buf;

typedef struct {
    char id[UUID_LEN + 1];
    char title[TITLE_MAX];
    uint32_t pending;
    uint32_t pid;
    uint8_t is_open;
} Session;

typedef struct {
    uint32_t cleared;
    uint64_t freed_tokens;
    int err; /* 0=ok, 1=not_found, 2=db_err, 3=already_clean */
    uint8_t was_open;
    char title[TITLE_MAX];
    char id[UUID_LEN + 1];
    char msg[192];
} CleanResult;

typedef struct {
    int64_t ts;
    uint32_t cleared;
    uint64_t freed_tokens;
    char id[UUID_LEN + 1];
    char title[TITLE_MAX];
} StatEntry;

/* proto.c */
void buf_free(Buf *b);
bool pb_set_status_cleared(const uint8_t *in, size_t len, Buf *out);
bool pb_clean_gen_metadata(const uint8_t *in, size_t len,
                           const uint8_t *cleared_bits, uint32_t max_step,
                           Buf *out, uint64_t *freed_tokens);

/* core.c */
const char *agy_base_dir(void);
size_t agy_find_active(Session *out, size_t cap);
bool agy_lookup_session(const char *query, Session *out);
bool agy_ocr_image(const char *img_path, char *out_text, size_t cap);
CleanResult agy_clean_session(const char *uuid);
size_t agy_load_stats(StatEntry **out, uint64_t *tot_calls, uint64_t *tot_tokens);
bool agy_is_image_path(const char *s);

#endif
