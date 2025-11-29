#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define INITIAL_STACK_CAP 32
#define INITIAL_COUNT_CAP 64
#define TEMPLATE_NAME_MAX 128
#define PAGE_TITLE_MAX 512
#define INITIAL_HIT_CAP 16
#define INITIAL_OUTPUT_CAP 32
#define TEXT_BUFFER_INITIAL 4096
#define WINDOW_BEFORE 1024
#define WINDOW_AFTER 1024

typedef struct {
    char name[TEMPLATE_NAME_MAX];
} TemplateFrame;

typedef struct {
    char *name;
    size_t count;
} TemplateCount;

typedef struct {
    TemplateFrame *frames;
    size_t size;
    size_t capacity;
} TemplateStack;

typedef struct {
    TemplateCount *items;
    size_t size;
    size_t capacity;
} TemplateStats;

typedef struct {
    char title[PAGE_TITLE_MAX];
    char templ[TEMPLATE_NAME_MAX];
    size_t offset;
} HitEntry;

typedef struct {
    HitEntry *items;
    size_t size;
    size_t capacity;
} HitList;

typedef struct {
    char normalized[20];
    char templ[TEMPLATE_NAME_MAX];
    size_t offset;
    int valid;
    char raw[128];
    char context[64];
} OutputEntry;

typedef struct {
    OutputEntry *items;
    size_t size;
    size_t capacity;
} OutputSet;

#define INDEX_TITLE_LEN 256

typedef struct {
    char title[INDEX_TITLE_LEN];
    int64_t offset;
    int64_t length;
} ArticleIndex;

typedef struct {
    FILE *fp;
    char *line;
    size_t cap;
    HitEntry current;
    int has_current;
} HitReader;

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} TextBuffer;

static void extract_isbns_from_text(const char *title, const char *text, size_t length, FILE *out);
static void run_isbn_extract_auto(const char *dump_path, const char *output_path);
static void run_isbn_extract_with_hits(const char *dump_path, const char *hits_path, FILE *hits_fp, const char *output_path);
static int is_valid_isbn10(const char *digits);
static int is_valid_isbn13(const char *digits);

static char *dup_string(const char *src) {
    size_t len = strlen(src) + 1;
    char *dst = malloc(len);
    if (!dst) {
        fprintf(stderr, "Out of memory while duplicating string.\n");
        exit(EXIT_FAILURE);
    }
    memcpy(dst, src, len);
    return dst;
}

static void stack_init(TemplateStack *stack) {
    stack->frames = malloc(INITIAL_STACK_CAP * sizeof(TemplateFrame));
    if (!stack->frames) {
        fprintf(stderr, "Out of memory while allocating template stack.\n");
        exit(EXIT_FAILURE);
    }
    stack->capacity = INITIAL_STACK_CAP;
    stack->size = 0;
}

static void stack_free(TemplateStack *stack) {
    free(stack->frames);
    stack->frames = NULL;
    stack->capacity = 0;
    stack->size = 0;
}

static void stack_push(TemplateStack *stack, const char *name) {
    if (stack->size == stack->capacity) {
        size_t new_capacity = stack->capacity * 2;
        TemplateFrame *new_frames = realloc(stack->frames, new_capacity * sizeof(TemplateFrame));
        if (!new_frames) {
            fprintf(stderr, "Out of memory while growing template stack.\n");
            exit(EXIT_FAILURE);
        }
        stack->frames = new_frames;
        stack->capacity = new_capacity;
    }
    strncpy(stack->frames[stack->size].name, name, TEMPLATE_NAME_MAX - 1);
    stack->frames[stack->size].name[TEMPLATE_NAME_MAX - 1] = '\0';
    stack->size++;
}

static void stack_pop(TemplateStack *stack) {
    if (stack->size > 0) {
        stack->size--;
    }
}

static const char *stack_top(const TemplateStack *stack) {
    if (stack->size == 0) {
        return "<PLAIN>";
    }
    return stack->frames[stack->size - 1].name;
}

static void stats_init(TemplateStats *stats) {
    stats->items = malloc(INITIAL_COUNT_CAP * sizeof(TemplateCount));
    if (!stats->items) {
        fprintf(stderr, "Out of memory while allocating template stats.\n");
        exit(EXIT_FAILURE);
    }
    stats->capacity = INITIAL_COUNT_CAP;
    stats->size = 0;
}

static void stats_free(TemplateStats *stats) {
    if (!stats->items) {
        return;
    }
    for (size_t i = 0; i < stats->size; ++i) {
        free(stats->items[i].name);
    }
    free(stats->items);
    stats->items = NULL;
    stats->capacity = 0;
    stats->size = 0;
}

static size_t stats_find(TemplateStats *stats, const char *name) {
    for (size_t i = 0; i < stats->size; ++i) {
        if (strcmp(stats->items[i].name, name) == 0) {
            return i;
        }
    }
    if (stats->size == stats->capacity) {
        size_t new_capacity = stats->capacity * 2;
        TemplateCount *new_items = realloc(stats->items, new_capacity * sizeof(TemplateCount));
        if (!new_items) {
            fprintf(stderr, "Out of memory while growing template stats.\n");
            exit(EXIT_FAILURE);
        }
        stats->items = new_items;
        stats->capacity = new_capacity;
    }
    stats->items[stats->size].name = dup_string(name);
    if (!stats->items[stats->size].name) {
        fprintf(stderr, "Out of memory while duplicating template name.\n");
        exit(EXIT_FAILURE);
    }
    stats->items[stats->size].count = 0;
    stats->size++;
    return stats->size - 1;
}

static void stats_increment(TemplateStats *stats, const char *name) {
    size_t idx = stats_find(stats, name);
    stats->items[idx].count++;
}

static int compare_counts_desc(const void *a, const void *b) {
    const TemplateCount *ca = (const TemplateCount *)a;
    const TemplateCount *cb = (const TemplateCount *)b;
    if (cb->count > ca->count) {
        return 1;
    } else if (cb->count < ca->count) {
        return -1;
    }
    return strcmp(ca->name, cb->name);
}

static void trim_newline(char *line) {
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
}

static int read_line_dynamic(FILE *fp, char **line, size_t *cap) {
    if (!*line) {
        *cap = 4096;
        *line = malloc(*cap);
        if (!*line) {
            fprintf(stderr, "Out of memory while allocating input buffer.\n");
            exit(EXIT_FAILURE);
        }
    }
    if (!fgets(*line, (int)*cap, fp)) {
        return 0;
    }
    size_t len = strlen(*line);
    while (len > 0 && (*line)[len - 1] != '\n' && !feof(fp)) {
        size_t new_cap = (*cap) * 2;
        char *tmp = realloc(*line, new_cap);
        if (!tmp) {
            fprintf(stderr, "Out of memory while expanding input buffer.\n");
            exit(EXIT_FAILURE);
        }
        *line = tmp;
        *cap = new_cap;
        if (!fgets(*line + len, (int)(*cap - len), fp)) {
            break;
        }
        len = strlen(*line);
    }
    return 1;
}

static void hit_list_init(HitList *list) {
    list->items = malloc(INITIAL_HIT_CAP * sizeof(HitEntry));
    if (!list->items) {
        fprintf(stderr, "Out of memory while allocating hit list.\n");
        exit(EXIT_FAILURE);
    }
    list->capacity = INITIAL_HIT_CAP;
    list->size = 0;
}

static void hit_list_reset(HitList *list) {
    list->size = 0;
}

static void hit_list_push(HitList *list, const HitEntry *entry) {
    if (list->size == list->capacity) {
        size_t new_capacity = list->capacity * 2;
        HitEntry *tmp = realloc(list->items, new_capacity * sizeof(HitEntry));
        if (!tmp) {
            fprintf(stderr, "Out of memory while growing hit list.\n");
            exit(EXIT_FAILURE);
        }
        list->items = tmp;
        list->capacity = new_capacity;
    }
    list->items[list->size++] = *entry;
}

static void hit_list_free(HitList *list) {
    free(list->items);
    list->items = NULL;
    list->capacity = 0;
    list->size = 0;
}

static void output_set_init(OutputSet *set) {
    set->items = malloc(INITIAL_OUTPUT_CAP * sizeof(OutputEntry));
    if (!set->items) {
        fprintf(stderr, "Out of memory while allocating output set.\n");
        exit(EXIT_FAILURE);
    }
    set->capacity = INITIAL_OUTPUT_CAP;
    set->size = 0;
}

static int output_set_add(OutputSet *set, const char *templ, size_t offset, const char *normalized, const char *raw,
                          const char *context, int is_valid) {
    if (set->size == set->capacity) {
        size_t new_capacity = set->capacity * 2;
        OutputEntry *tmp = realloc(set->items, new_capacity * sizeof(OutputEntry));
        if (!tmp) {
            fprintf(stderr, "Out of memory while growing output set.\n");
            exit(EXIT_FAILURE);
        }
        set->items = tmp;
        set->capacity = new_capacity;
    }
    OutputEntry *entry = &set->items[set->size++];
    strncpy(entry->templ, templ, TEMPLATE_NAME_MAX - 1);
    entry->templ[TEMPLATE_NAME_MAX - 1] = '\0';
    strncpy(entry->normalized, normalized, sizeof(entry->normalized) - 1);
    entry->normalized[sizeof(entry->normalized) - 1] = '\0';
    entry->offset = offset;
    entry->valid = is_valid;
    if (raw) {
        strncpy(entry->raw, raw, sizeof(entry->raw) - 1);
        entry->raw[sizeof(entry->raw) - 1] = '\0';
    } else {
        entry->raw[0] = '\0';
    }
    if (context) {
        strncpy(entry->context, context, sizeof(entry->context) - 1);
        entry->context[sizeof(entry->context) - 1] = '\0';
    } else {
        entry->context[0] = '\0';
    }
    return 1;
}

static void output_set_free(OutputSet *set) {
    free(set->items);
    set->items = NULL;
    set->capacity = 0;
    set->size = 0;
}

static void text_buffer_init(TextBuffer *buf) {
    buf->capacity = TEXT_BUFFER_INITIAL;
    buf->data = malloc(buf->capacity);
    if (!buf->data) {
        fprintf(stderr, "Out of memory while allocating text buffer.\n");
        exit(EXIT_FAILURE);
    }
    buf->length = 0;
}

static void text_buffer_reset(TextBuffer *buf) {
    buf->length = 0;
}

static void text_buffer_ensure_capacity(TextBuffer *buf, size_t needed) {
    if (needed <= buf->capacity) {
        return;
    }
    while (buf->capacity < needed) {
        buf->capacity *= 2;
    }
    char *tmp = realloc(buf->data, buf->capacity);
    if (!tmp) {
        fprintf(stderr, "Out of memory while expanding text buffer.\n");
        exit(EXIT_FAILURE);
    }
    buf->data = tmp;
}

static void text_buffer_append(TextBuffer *buf, const char *data, size_t len) {
    if (len == 0) {
        return;
    }
    text_buffer_ensure_capacity(buf, buf->length + len + 1);
    memcpy(buf->data + buf->length, data, len);
    buf->length += len;
}

static void text_buffer_terminate(TextBuffer *buf) {
    text_buffer_ensure_capacity(buf, buf->length + 1);
    buf->data[buf->length] = '\0';
}

static void text_buffer_free(TextBuffer *buf) {
    free(buf->data);
    buf->data = NULL;
    buf->capacity = 0;
    buf->length = 0;
}

static int preceded_by_isbn_label(const char *text, size_t pos);
static int is_boundary_char(int c);
static void trim_token(char *token);
static void copy_trimmed(const char *src, size_t len, char *dest, size_t cap) {
    size_t start = 0;
    while (start < len && isspace((unsigned char)src[start])) {
        start++;
    }
    while (len > start && isspace((unsigned char)src[len - 1])) {
        len--;
    }
    size_t copy_len = len > start ? len - start : 0;
    if (copy_len >= cap) {
        copy_len = cap - 1;
    }
    if (copy_len > 0) {
        memcpy(dest, src + start, copy_len);
    }
    dest[copy_len] = '\0';
    if (copy_len == 0) {
        strncpy(dest, "<TEMPLATE>", cap - 1);
        dest[cap - 1] = '\0';
    }
}

static int starts_with_case_insensitive(const char *s, const char *prefix) {
    if (!s || !prefix) return 0;
    while (*prefix && *s) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) {
            return 0;
        }
        ++s;
        ++prefix;
    }
    return *prefix == '\0';
}

static int preceding_has_isbn_label(const char *text, size_t start) {
    const char *p = text + start;
    while (p > text) {
        if (p - text >= 2 && (unsigned char)p[-2] == 0xC2 && (unsigned char)p[-1] == 0xA0) {
            p -= 2;
            continue;
        }
        unsigned char ch = (unsigned char)p[-1];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == ':' || ch == '=' || ch == '(' || ch == '[') {
            p--;
            continue;
        }
        break;
    }
    if (p - text >= 4) {
        const char *q = p - 4;
        if ((toupper((unsigned char)q[0]) == 'I') && (toupper((unsigned char)q[1]) == 'S') &&
            (toupper((unsigned char)q[2]) == 'B') && (toupper((unsigned char)q[3]) == 'N')) {
            return 1;
        }
    }
    return 0;
}

static int is_probable_date_sequence(const char *normalized, size_t norm_len, const char *raw) {
    if (!raw) {
        return 0;
    }
    if (!(strchr(raw, '-') || strchr(raw, '.') || strchr(raw, '/'))) {
        return 0;
    }
    if (norm_len < 8) {
        return 0;
    }
    for (int k = 0; k < 8; ++k) {
        if (!isdigit((unsigned char)normalized[k])) {
            return 0;
        }
    }
    int year = (normalized[0] - '0') * 1000 + (normalized[1] - '0') * 100 +
               (normalized[2] - '0') * 10 + (normalized[3] - '0');
    int month = (normalized[4] - '0') * 10 + (normalized[5] - '0');
    int day = (normalized[6] - '0') * 10 + (normalized[7] - '0');
    if (year < 1500 || year > 2100) {
        return 0;
    }
    if (month < 1 || month > 12) {
        return 0;
    }
    if (day < 1 || day > 31) {
        return 0;
    }
    if (norm_len == 8) {
        return 1;
    }
    if (norm_len == 9 || norm_len == 10) {
        /* allow time suffix HH or HHmm */
        return 1;
    }
    return 0;
}

static int is_suspicious_fractional(const char *raw) {
    if (!raw) return 0;
    const char *slash = strchr(raw, '/');
    if (!slash) return 0;
    /* reject patterns like 23/2013-23-09 or 1111/12-1158 */
    int digits_before = 0;
    const char *p = raw;
    while (p < slash) {
        if (isdigit((unsigned char)*p)) {
            digits_before++;
        }
        p++;
    }
    if (digits_before <= 1) {
        return 0;
    }
    const char *after = slash + 1;
    while (*after == ' ') after++;
    int digits_after = 0;
    int consecutive_digits = 0;
    int has_dash = 0;
    int group_count = 0;
    int digits_in_group = 0;
    for (const char *q = after; *q; ++q) {
        if (isdigit((unsigned char)*q)) {
            digits_after++;
            consecutive_digits++;
            digits_in_group++;
        } else if (*q == '-' || *q == ' ') {
            if (*q == '-') has_dash = 1;
            consecutive_digits = 0;
            if (digits_in_group > 0) {
                group_count++;
                digits_in_group = 0;
            }
        } else {
            break;
        }
        if (consecutive_digits > 4) {
            /* long run after slash probably part of actual ISBN */
            return 0;
        }
    }
    if (digits_in_group > 0) {
        group_count++;
    }
    if (digits_after >= 2 && (has_dash || group_count >= 2)) {
        return 1;
    }
    return 0;
}

typedef struct {
    char raw[128];
    char normalized[20];
    size_t norm_len;
    size_t end_index;
} IsbnCandidate;

static int parse_isbn_candidate(const char *text, size_t limit, size_t start, IsbnCandidate *cand) {
    if (start >= limit) {
        return 0;
    }
    if (!isdigit((unsigned char)text[start])) {
        return 0;
    }

    size_t token_start = start;
    if (token_start > 0) {
        int prev = (unsigned char)text[token_start - 1];
        if (!is_boundary_char(prev) && !preceded_by_isbn_label(text, token_start)) {
            return 0;
        }
    }

    size_t raw_len = 0;
    size_t norm_len = 0;
    size_t j = token_start;

    while (j < limit && raw_len < sizeof(cand->raw) - 1) {
        unsigned char cj = (unsigned char)text[j];
        if (isdigit(cj)) {
            cand->raw[raw_len++] = (char)cj;
            if (norm_len < sizeof(cand->normalized) - 1) {
                cand->normalized[norm_len++] = (char)cj;
            }
            ++j;
        } else if (cj == '-' || cj == ' ') {
            cand->raw[raw_len++] = (char)cj;
            ++j;
        } else if (cj == '\t' || cj == '\r') {
            cand->raw[raw_len++] = ' ';
            ++j;
        } else if ((cj == 'X' || cj == 'x')) {
            if (norm_len >= 9 && norm_len < sizeof(cand->normalized) - 1) {
                cand->normalized[norm_len++] = 'X';
                cand->raw[raw_len++] = (char)cj;
                ++j;
            } else {
                break;
            }
        } else if (cj == 0xC2 && (j + 1) < limit && (unsigned char)text[j + 1] == 0xA0) {
            cand->raw[raw_len++] = ' ';
            j += 2;
        } else if (cj == 0xE2 && (j + 2) < limit) {
            unsigned char c1 = (unsigned char)text[j + 1];
            unsigned char c2 = (unsigned char)text[j + 2];
            if (c1 == 0x80 && (c2 >= 0x90 && c2 <= 0x95)) { /* hyphen, non-breaking hyphen, figure dash, en dash, em dash */
                cand->raw[raw_len++] = '-';
                j += 3;
            } else if (c1 == 0x80 && (c2 == 0x88 || c2 == 0x89 || c2 == 0x8A)) { /* en quad/space variants */
                cand->raw[raw_len++] = ' ';
                j += 3;
            } else if (c1 == 0x88 && c2 == 0x92) { /* minus sign */
                cand->raw[raw_len++] = '-';
                j += 3;
            } else {
                break;
            }
        } else {
            break;
        }
    }

    cand->raw[raw_len] = '\0';
    cand->normalized[norm_len] = '\0';

    trim_token(cand->raw);

    if (norm_len != 10 && norm_len != 13) {
        return 0;
    }

    if (j < limit && !is_boundary_char((unsigned char)text[j])) {
        return 0;
    }

    cand->norm_len = norm_len;
    cand->end_index = j;
    return 1;
}

static void emit_isbn_record(FILE *out, const char *title, const char *context, size_t offset, const char *normalized,
                             const char *raw, int is_valid) {
    const char *kind = (strlen(normalized) == 13) ? "ISBN13" : "ISBN10";
    fprintf(out, "%s\t%s\t%zu\t%s\t%s\t%s\t%c\t%s\n", title, context, offset, kind, normalized,
            raw && raw[0] ? raw : normalized, is_valid ? '1' : '0', context);
}

static size_t consume_closing_braces(const char *text, size_t length, size_t index, TemplateStack *stack) {
    size_t j = index;
    size_t braces = 0;
    while (j < length && text[j] == '}') {
        braces++;
        j++;
    }
    size_t pops = braces / 2;
    for (size_t k = 0; k < pops && stack->size > 0; ++k) {
        stack_pop(stack);
    }
    return j;
}

static int is_unicode_space_sequence(const char *text, size_t length, size_t index, size_t *advance, char replacement) {
    if ((unsigned char)text[index] == 0xC2 && index + 1 < length && (unsigned char)text[index + 1] == 0xA0) {
        *advance = 2;
        return replacement;
    }
    if ((unsigned char)text[index] == 0xE2 && index + 2 < length) {
        unsigned char c1 = (unsigned char)text[index + 1];
        unsigned char c2 = (unsigned char)text[index + 2];
        if (c1 == 0x80 && (c2 == 0x88 || c2 == 0x89 || c2 == 0x8A || c2 == 0x8B)) {
            *advance = 3;
            return replacement;
        }
    }
    return 0;
}

static int is_unicode_dash_sequence(const char *text, size_t length, size_t index, size_t *advance) {
    if ((unsigned char)text[index] == 0xE2 && index + 2 < length) {
        unsigned char c1 = (unsigned char)text[index + 1];
        unsigned char c2 = (unsigned char)text[index + 2];
        if (c1 == 0x80 && (c2 >= 0x90 && c2 <= 0x95)) {
            *advance = 3;
            return '-';
        }
        if (c1 == 0x88 && c2 == 0x92) {
            *advance = 3;
            return '-';
        }
    }
    return 0;
}

static void extract_isbns_from_text(const char *title, const char *text, size_t length, FILE *out) {
    TemplateStack stack;
    stack_init(&stack);
    char link_context[64];
    link_context[0] = '\0';
    int link_depth = 0;

    size_t i = 0;
    while (i < length) {
        unsigned char c = (unsigned char)text[i];
        if (c == '{' && i + 1 < length && text[i + 1] == '{') {
            if (i + 2 < length && text[i + 2] == '{') {
                i += 3;
                continue;
            }
            size_t j = i + 2;
            while (j < length && text[j] == '{') {
                j++;
            }
            size_t name_start = j;
            while (j < length && text[j] == ' ') {
                j++;
            }
            name_start = j;
            while (j < length && text[j] != '|' && text[j] != '}' && text[j] != '\n') {
                j++;
            }
            char name[TEMPLATE_NAME_MAX];
            copy_trimmed(text + name_start, j - name_start, name, sizeof(name));
            stack_push(&stack, name);
            i = j;
            continue;
        }
        if (c == '}' && i + 1 < length && text[i + 1] == '}') {
            size_t next = consume_closing_braces(text, length, i, &stack);
            i = next;
            continue;
        }
        if (c == '[' && i + 1 < length && text[i + 1] == '[') {
            size_t j = i + 2;
            while (j < length && text[j] == '[') {
                j++;
            }
            while (j < length && text[j] == ' ') {
                j++;
            }
            size_t target_start = j;
            while (j < length && text[j] != '|' && text[j] != ']' && text[j] != '\n') {
                j++;
            }
            size_t target_len = j > target_start ? j - target_start : 0;
            if (target_len >= sizeof(link_context)) {
                target_len = sizeof(link_context) - 1;
            }
            if (target_len > 0) {
                memcpy(link_context, text + target_start, target_len);
                link_context[target_len] = '\0';
            } else {
                link_context[0] = '\0';
            }
            link_depth++;
            i = j;
            continue;
        }
        if (c == ']' && i + 1 < length && text[i + 1] == ']') {
            size_t j = i;
            while (j < length && text[j] == ']') {
                j++;
            }
            size_t closings = (j - i) / 2;
            if (closings > 0 && link_depth > 0) {
                if (link_depth <= (int)closings) {
                    link_depth = 0;
                    link_context[0] = '\0';
                } else {
                    link_depth -= (int)closings;
                }
            }
            i = j;
            continue;
        }

        if (isdigit(c)) {
            size_t start = i;
            char raw[256];
            size_t raw_len = 0;
            char normalized[32];
            size_t norm_len = 0;
            int digits = 0;
            int x_count = 0;
            size_t j = i;
            while (j < length) {
                unsigned char cj = (unsigned char)text[j];
                if (isdigit(cj)) {
                    if (raw_len < sizeof(raw) - 1) raw[raw_len++] = text[j];
                    if (norm_len < sizeof(normalized) - 1) {
                        normalized[norm_len++] = text[j];
                    }
                    digits++;
                    j++;
                    continue;
                }
                if ((cj == 'X' || cj == 'x')) {
                    if (raw_len < sizeof(raw) - 1) raw[raw_len++] = 'X';
                    if (norm_len < sizeof(normalized) - 1) {
                        normalized[norm_len++] = 'X';
                    }
                    digits++;
                    x_count++;
                    j++;
                    continue;
                }
                if (cj == '-' || cj == ' ' || cj == '\t' || cj == '\r' || cj == '|'
                    || cj == '/') {
                    if (raw_len < sizeof(raw) - 1) {
                        raw[raw_len++] = (cj == '\t' || cj == '\r') ? ' ' : text[j];
                    }
                    j++;
                    continue;
                }
                size_t advance = 0;
                int repl = is_unicode_dash_sequence(text, length, j, &advance);
                if (repl) {
                    if (raw_len < sizeof(raw) - 1) raw[raw_len++] = (char)repl;
                    j += advance;
                    continue;
                }
                repl = is_unicode_space_sequence(text, length, j, &advance, ' ');
                if (repl) {
                    if (raw_len < sizeof(raw) - 1) raw[raw_len++] = (char)repl;
                    j += advance;
                    continue;
                }
                break;
            }
            if (raw_len == 0) {
                i++;
                continue;
            }
            while (raw_len > 0 && (raw[raw_len - 1] == ' ' || raw[raw_len - 1] == '-' || raw[raw_len - 1] == '.' ||
                                   raw[raw_len - 1] == ':' || raw[raw_len - 1] == ';' || raw[raw_len - 1] == ',')) {
                raw_len--;
            }
            raw[raw_len] = '\0';
            normalized[norm_len] = '\0';

            if ((norm_len == 10 || norm_len == 13) && digits >= 10) {
                int has_label = preceding_has_isbn_label(text, start);
                int has_hyphen = strchr(raw, '-') != NULL;
                int context_has_isbn = 0;
                if (stack.size > 0) {
                    const char *ctx = stack_top(&stack);
                    if (starts_with_case_insensitive(ctx, "ISBN")) {
                        context_has_isbn = 1;
                    }
                }
                if (!context_has_isbn && link_depth > 0) {
                    if (starts_with_case_insensitive(link_context, "Special:BookSources") ||
                        starts_with_case_insensitive(link_context, "Spezial:ISBN") ||
                        starts_with_case_insensitive(link_context, "Special:ISBN")) {
                        context_has_isbn = 1;
                    }
                }
                int looks_like_date = is_probable_date_sequence(normalized, norm_len, raw);
                int looks_like_fraction = is_suspicious_fractional(raw);
                if ((!has_hyphen && !has_label && !context_has_isbn) ||
                    (looks_like_date && !has_label && !context_has_isbn) ||
                    (looks_like_fraction && !has_label && !context_has_isbn)) {
                    i = j;
                    continue;
                }
                if (x_count > 0 && normalized[norm_len - 1] != 'X') {
                    // X not at the end → skip
                } else {
                    int valid = 0;
                    if (norm_len == 10) {
                        if (!(normalized[0] == '9' && normalized[1] == '7' && normalized[2] == '8') &&
                            !(normalized[0] == '9' && normalized[1] == '7' && normalized[2] == '9') &&
                            !(has_label || context_has_isbn)) {
                            i = j;
                            continue;
                        }
                        valid = is_valid_isbn10(normalized);
                    } else if (norm_len == 13) {
                        if (!((normalized[0] == '9' && normalized[1] == '7' && normalized[2] == '8') ||
                              (normalized[0] == '9' && normalized[1] == '7' && normalized[2] == '9'))) {
                            if (!(has_label || context_has_isbn)) {
                                i = j;
                                continue;
                            }
                        }
                        valid = is_valid_isbn13(normalized);
                    }
                    const char *context = "<PLAIN>";
                    if (stack.size > 0) {
                        context = stack_top(&stack);
                    } else if (link_depth > 0) {
                        context = link_context[0] ? link_context : "<LINK>";
                    }
                    emit_isbn_record(out, title, context, start, normalized, raw, valid);
                }
            }
            i = j;
            continue;
        }
        i++;
    }
    stack_free(&stack);
}

typedef struct {
    TemplateStack stack;
    TemplateStats stats;
    char current_title[PAGE_TITLE_MAX];
    size_t text_offset;
    int within_text;
    int matching_text; /* signals we are ready to process characters */
    char pending_template_name[TEMPLATE_NAME_MAX];
    FILE *out_stream;
    int in_template;
    int brace_depth;
    int in_link;
    int link_nesting;
    char template_param_buffer[512];
    size_t template_param_len;
} ScanContext;

static void context_init(ScanContext *ctx) {
    stack_init(&ctx->stack);
    stats_init(&ctx->stats);
    ctx->current_title[0] = '\0';
    ctx->text_offset = 0;
    ctx->within_text = 0;
    ctx->matching_text = 0;
    ctx->pending_template_name[0] = '\0';
    ctx->out_stream = stdout;
}

static void context_reset_text(ScanContext *ctx) {
    ctx->text_offset = 0;
    ctx->within_text = 1;
    ctx->stack.size = 0;
    ctx->in_template = 0;
    ctx->brace_depth = 0;
    ctx->in_link = 0;
    ctx->link_nesting = 0;
    ctx->template_param_len = 0;
}

static void context_leave_text(ScanContext *ctx) {
    ctx->within_text = 0;
    ctx->matching_text = 0;
    ctx->pending_template_name[0] = '\0';
    ctx->in_template = 0;
    ctx->brace_depth = 0;
    ctx->in_link = 0;
    ctx->link_nesting = 0;
    ctx->template_param_len = 0;
}

static void set_title(ScanContext *ctx, const char *value) {
    size_t len = strlen(value);
    if (len >= PAGE_TITLE_MAX) {
        len = PAGE_TITLE_MAX - 1;
    }
    memcpy(ctx->current_title, value, len);
    ctx->current_title[len] = '\0';
}

static void extract_text_between(const char *src, const char *open, const char *close, char *out, size_t cap) {
    const char *start = strstr(src, open);
    if (!start) {
        out[0] = '\0';
        return;
    }
    start += strlen(open);
    const char *end = strstr(start, close);
    if (!end) {
        out[0] = '\0';
        return;
    }
    size_t len = (size_t)(end - start);
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(out, start, len);
    out[len] = '\0';
}

static void push_template_if_any(ScanContext *ctx, const char *line, size_t *index, size_t length) {
    size_t i = *index;
    if (i + 1 >= length) {
        return;
    }
    if (line[i] == '{' && line[i + 1] == '{') {
        size_t brace_count = 2;
        size_t j = i + 2;
        while (j < length && line[j] == '{') {
            brace_count++;
            j++;
        }
        if (brace_count >= 3) {
            *index = j - 1;
            return; /* parameter {{{ */
        }
        while (j < length && isspace((unsigned char)line[j])) {
            j++;
        }
        size_t name_start = j;
        while (j < length) {
            char c = line[j];
            if (c == '|' || c == '}' || c == '\n' || c == '\r') {
                break;
            }
            j++;
        }
        size_t name_len = j - name_start;
        if (name_len > 0) {
            char name[TEMPLATE_NAME_MAX];
            if (name_len >= TEMPLATE_NAME_MAX) {
                name_len = TEMPLATE_NAME_MAX - 1;
            }
            memcpy(name, line + name_start, name_len);
            name[name_len] = '\0';
            /* Trim trailing spaces */
            while (name_len > 0 && isspace((unsigned char)name[name_len - 1])) {
                name[--name_len] = '\0';
            }
            stack_push(&ctx->stack, name);
        } else {
            stack_push(&ctx->stack, "<UNKNOWN>");
        }
        *index = j - 1;
    }
}

static void pop_template_if_any(ScanContext *ctx, const char *line, size_t *index, size_t length) {
    size_t i = *index;
    if (i + 1 >= length) {
        return;
    }
    if (line[i] == '}' && line[i + 1] == '}') {
        size_t brace_count = 2;
        size_t j = i + 2;
        while (j < length && line[j] == '}') {
            brace_count++;
            j++;
        }
        if (brace_count >= 3) {
            *index = j - 1;
            return; /* parameter }}} */
        }
        if (ctx->stack.size > 0) {
            stack_pop(&ctx->stack);
        }
        *index = j - 1;
    }
}

static void output_location(const ScanContext *ctx, size_t absolute_offset, const char *template_name) {
    FILE *out = ctx->out_stream ? ctx->out_stream : stdout;
    fprintf(out, "%s\t%s\t%zu\n", ctx->current_title[0] ? ctx->current_title : "<NO-TITLE>", template_name,
            absolute_offset);
}

static void process_text_segment(ScanContext *ctx, const char *segment, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        push_template_if_any(ctx, segment, &i, length);
        pop_template_if_any(ctx, segment, &i, length);

        if (i >= length) {
            break;
        }

        int advanced = 0;

        if ((segment[i] == 'I' || segment[i] == 'i') && (i + 3) < length) {
            if ((segment[i + 1] == 'S' || segment[i + 1] == 's') &&
                (segment[i + 2] == 'B' || segment[i + 2] == 'b') &&
                (segment[i + 3] == 'N' || segment[i + 3] == 'n')) {
                size_t j = i + 4;
                while (j < length && (segment[j] == ' ' || segment[j] == '\t' || segment[j] == '\r' ||
                                       segment[j] == ':' || segment[j] == '=')) {
                    ++j;
                }
                while (j < length && !isdigit((unsigned char)segment[j]) && segment[j] != '\0') {
                    if (!is_boundary_char((unsigned char)segment[j])) {
                        break;
                    }
                    ++j;
                }
                if (j < length && isdigit((unsigned char)segment[j])) {
                    IsbnCandidate cand;
                    if (parse_isbn_candidate(segment, length, j, &cand)) {
                        const char *templ_name = stack_top(&ctx->stack);
                        size_t absolute_offset = ctx->text_offset + j;
                        output_location(ctx, absolute_offset, templ_name);
                        stats_increment(&ctx->stats, templ_name);
                        i = cand.end_index ? cand.end_index - 1 : j;
                        advanced = 1;
                    } else {
                        const char *templ_name = stack_top(&ctx->stack);
                        size_t absolute_offset = ctx->text_offset + j;
                        output_location(ctx, absolute_offset, templ_name);
                        stats_increment(&ctx->stats, templ_name);
                        i = (j > 0) ? j - 1 : i;
                        advanced = 1;
                    }
                }
            }
        }

        if (advanced) {
            continue;
        }

        if (isdigit((unsigned char)segment[i])) {
            IsbnCandidate cand;
            if (parse_isbn_candidate(segment, length, i, &cand)) {
                const char *templ_name = stack_top(&ctx->stack);
                size_t absolute_offset = ctx->text_offset + i;
                output_location(ctx, absolute_offset, templ_name);
                stats_increment(&ctx->stats, templ_name);
                i = cand.end_index ? cand.end_index - 1 : i;
            }
        }
    }
    ctx->text_offset += length;
}

static void process_line(ScanContext *ctx, char *line) {
    trim_newline(line);

    if (!ctx->within_text) {
        /* Capture title */
        if (strstr(line, "<title>") != NULL) {
            char buffer[PAGE_TITLE_MAX];
            extract_text_between(line, "<title>", "</title>", buffer, sizeof(buffer));
            if (buffer[0]) {
                set_title(ctx, buffer);
            }
        }
    }

    if (!ctx->within_text) {
        char *text_open = strstr(line, "<text");
        if (text_open) {
            char *start = strchr(text_open, '>');
            if (!start) {
                ctx->matching_text = 1;
                return;
            }
            start++;
            char *close = strstr(start, "</text>");
            if (close) {
                size_t len = (size_t)(close - start);
                process_text_segment(ctx, start, len);
                context_leave_text(ctx);
            } else {
                size_t len = strlen(start);
                context_reset_text(ctx);
                process_text_segment(ctx, start, len);
            }
            return;
        }
        return;
    }

    if (ctx->within_text) {
        char *close = strstr(line, "</text>");
        if (close) {
            size_t len = (size_t)(close - line);
            process_text_segment(ctx, line, len);
            context_leave_text(ctx);
        } else {
            process_text_segment(ctx, line, strlen(line));
        }
    }
}

static void run_isbn_locator(const char *path, FILE *out_stream) {
    FILE *out = out_stream ? out_stream : stdout;
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "Failed to open %s\n", path);
        exit(EXIT_FAILURE);
    }
    ScanContext ctx;
    context_init(&ctx);
    ctx.out_stream = out;

    char *line = NULL;
    size_t cap = 0;

    while (read_line_dynamic(fp, &line, &cap)) {
        process_line(&ctx, line);
    }

    free(line);
    fclose(fp);

    /* Output summary */
    if (ctx.stats.size > 0) {
        qsort(ctx.stats.items, ctx.stats.size, sizeof(TemplateCount), compare_counts_desc);
        fprintf(out, "#SUMMARY\n");
        for (size_t i = 0; i < ctx.stats.size; ++i) {
            fprintf(out, "%s\t%zu\n", ctx.stats.items[i].name, ctx.stats.items[i].count);
        }
    }

    fflush(out);

    stats_free(&ctx.stats);
    stack_free(&ctx.stack);
}

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage:\n");
    fprintf(stderr, "  %s -isbnlocator <dump.xml>\n", prog);
    fprintf(stderr, "  %s -isbnconfig <summary.tsv> <min-count> <output.tsv>\n", prog);
    fprintf(stderr, "  %s -isbnextract <dump.xml> [<hits.tsv> [<output.tsv>]]\n", prog);
}

static int parse_size(const char *text, size_t *value) {
    char *end = NULL;
    unsigned long long parsed = strtoull(text, &end, 10);
    if (!end || *end != '\0') {
        return 0;
    }
    *value = (size_t)parsed;
    return 1;
}

static int hit_reader_next(HitReader *reader, HitEntry *out) {
    while (read_line_dynamic(reader->fp, &reader->line, &reader->cap)) {
        trim_newline(reader->line);
        if (!reader->line[0]) {
            continue;
        }
        if (reader->line[0] == '#') {
            return 0;
        }
        char *first_tab = strchr(reader->line, '\t');
        if (!first_tab) {
            continue;
        }
        char *second_tab = strchr(first_tab + 1, '\t');
        if (!second_tab) {
            continue;
        }
        *first_tab = '\0';
        *second_tab = '\0';
        size_t offset = 0;
        if (!parse_size(second_tab + 1, &offset)) {
            continue;
        }
        strncpy(out->title, reader->line, PAGE_TITLE_MAX - 1);
        out->title[PAGE_TITLE_MAX - 1] = '\0';
        strncpy(out->templ, first_tab + 1, TEMPLATE_NAME_MAX - 1);
        out->templ[TEMPLATE_NAME_MAX - 1] = '\0';
        out->offset = offset;
        return 1;
    }
    return 0;
}

static void hit_reader_init_path(HitReader *reader, const char *path) {
    reader->fp = fopen(path, "r");
    if (!reader->fp) {
        fprintf(stderr, "Failed to open hits file %s\n", path);
        exit(EXIT_FAILURE);
    }
    reader->line = NULL;
    reader->cap = 0;
    reader->has_current = hit_reader_next(reader, &reader->current);
}

static void hit_reader_init_file(HitReader *reader, FILE *fp) {
    reader->fp = fp;
    reader->line = NULL;
    reader->cap = 0;
    reader->has_current = hit_reader_next(reader, &reader->current);
}

static void hit_reader_close(HitReader *reader, int close_fp) {
    if (close_fp && reader->fp) {
        fclose(reader->fp);
    }
    free(reader->line);
    reader->line = NULL;
    reader->cap = 0;
    reader->fp = NULL;
    reader->has_current = 0;
}

static void collect_hits_for_title(HitReader *reader, const char *title, HitList *list) {
    hit_list_reset(list);
    if (!reader->has_current) {
        return;
    }
    int cmp = strcmp(reader->current.title, title);
    while (reader->has_current && cmp < 0) {
        reader->has_current = hit_reader_next(reader, &reader->current);
        if (!reader->has_current) {
            return;
        }
        cmp = strcmp(reader->current.title, title);
    }
    while (reader->has_current && cmp == 0) {
        hit_list_push(list, &reader->current);
        reader->has_current = hit_reader_next(reader, &reader->current);
        if (!reader->has_current) {
            break;
        }
        cmp = strcmp(reader->current.title, title);
    }
}

static int preceded_by_isbn_label(const char *text, size_t pos) {
    if (pos < 4) {
        return 0;
    }
    char c0 = text[pos - 4];
    char c1 = text[pos - 3];
    char c2 = text[pos - 2];
    char c3 = text[pos - 1];
    return ((c0 == 'I' || c0 == 'i') && (c1 == 'S' || c1 == 's') &&
            (c2 == 'B' || c2 == 'b') && (c3 == 'N' || c3 == 'n'));
}

static int is_boundary_char(int c) {
    if (c == 0) {
        return 1;
    }
    if (isspace((unsigned char)c)) {
        return 1;
    }
    switch (c) {
        case '{':
        case '}':
        case '[':
        case ']':
        case '(':
        case ')':
        case '<':
        case '>':
        case '|':
        case ';':
        case ':':
        case ',':
        case '.':
        case '!':
        case '?':
        case '\'':
        case '"':
        case '/':
        case '\\':
        case '&':
        case '+':
        case '=':
            return 1;
        default:
            return 0;
    }
}

static int is_valid_isbn10(const char *digits) {
    for (int i = 0; i < 9; ++i) {
        if (!isdigit((unsigned char)digits[i])) {
            return 0;
        }
    }
    if (!(isdigit((unsigned char)digits[9]) || digits[9] == 'X')) {
        return 0;
    }
    int sum = 0;
    for (int i = 0; i < 9; ++i) {
        sum += (10 - i) * (digits[i] - '0');
    }
    int last = (digits[9] == 'X') ? 10 : (digits[9] - '0');
    sum += last;
    return (sum % 11) == 0;
}

static int is_valid_isbn13(const char *digits) {
    for (int i = 0; i < 13; ++i) {
        if (!isdigit((unsigned char)digits[i])) {
            return 0;
        }
    }
    int sum = 0;
    for (int i = 0; i < 13; ++i) {
        int d = digits[i] - '0';
        sum += (i % 2 == 0) ? d : d * 3;
    }
    return (sum % 10) == 0;
}

static void trim_token(char *token) {
    size_t len = strlen(token);
    while (len > 0 && (token[len - 1] == ' ' || token[len - 1] == '-')) {
        token[--len] = '\0';
    }
    size_t start = 0;
    while (token[start] == ' ' || token[start] == '-') {
        start++;
    }
    if (start > 0) {
        memmove(token, token + start, len - start + 1);
    }
}

static void collect_isbn_window(const char *title, const char *text, size_t length, size_t start, size_t end,
                                const HitEntry *hit, FILE *out, OutputSet *guard) {
    if (start >= end || start >= length) {
        return;
    }
    if (end > length) {
        end = length;
    }
    size_t i = start;
    while (i < end) {
        unsigned char ch = (unsigned char)text[i];
        if (!isdigit(ch)) {
            ++i;
            continue;
        }
        IsbnCandidate cand;
        if (!parse_isbn_candidate(text, end, i, &cand)) {
            ++i;
            continue;
        }

        int valid13 = (cand.norm_len == 13) && is_valid_isbn13(cand.normalized);
        int valid10 = (cand.norm_len == 10) && is_valid_isbn10(cand.normalized);
        int is_valid = (valid13 || valid10);
        const char *kind = (cand.norm_len == 13) ? "ISBN13" : "ISBN10";
        if (output_set_add(guard, hit->templ, hit->offset, cand.normalized,
                   cand.raw[0] ? cand.raw : NULL, hit->templ, is_valid)) {
            fprintf(out, "%s\t%s\t%zu\t%s\t%s\t%s\t%c\t%s\n", title, hit->templ, hit->offset, kind,
                cand.normalized, cand.raw[0] ? cand.raw : cand.normalized, is_valid ? '1' : '0', hit->templ);
        }
        i = cand.end_index;
    }
}

static void process_page_hits(const char *title, const TextBuffer *buffer, const HitList *hits, FILE *out) {
    if (hits->size == 0) {
        return;
    }
    if (buffer->length == 0) {
        return;
    }
    OutputSet guard;
    output_set_init(&guard);

    const char *text = buffer->data;
    size_t length = buffer->length;

    for (size_t i = 0; i < hits->size; ++i) {
        const HitEntry *hit = &hits->items[i];
        size_t start = (hit->offset > WINDOW_BEFORE) ? (hit->offset - WINDOW_BEFORE) : 0;
        size_t end = hit->offset + WINDOW_AFTER;
        if (end > length) {
            end = length;
        }
        collect_isbn_window(title, text, length, start, end, hit, out, &guard);
    }

    output_set_free(&guard);
}

static void run_isbn_extract_auto(const char *dump_path, const char *output_path) {
    FILE *dump = fopen(dump_path, "r");
    if (!dump) {
        fprintf(stderr, "Failed to open dump file %s\n", dump_path);
        exit(EXIT_FAILURE);
    }

    FILE *out = NULL;
    int close_out = 0;
    if (output_path) {
        out = fopen(output_path, "w");
        if (!out) {
            fprintf(stderr, "Failed to create output file %s\n", output_path);
            fclose(dump);
            exit(EXIT_FAILURE);
        }
        close_out = 1;
    } else {
        out = stdout;
    }

    fprintf(out, "# title\ttemplate\thit_offset\tkind\tnormalized\traw\tvalid\tcontext\n");

    TextBuffer buffer;
    text_buffer_init(&buffer);

    char *line = NULL;
    size_t cap = 0;
    int inside_page = 0;
    int inside_text = 0;
    char current_title[PAGE_TITLE_MAX];
    current_title[0] = '\0';

    while (read_line_dynamic(dump, &line, &cap)) {
        trim_newline(line);
        if (!inside_page) {
            if (strstr(line, "<page>") != NULL) {
                inside_page = 1;
                inside_text = 0;
                current_title[0] = '\0';
                text_buffer_reset(&buffer);
            }
            continue;
        }

        if (!inside_text) {
            if (strstr(line, "<title>") != NULL) {
                char buffer_title[PAGE_TITLE_MAX];
                extract_text_between(line, "<title>", "</title>", buffer_title, sizeof(buffer_title));
                if (buffer_title[0]) {
                    size_t len = strlen(buffer_title);
                    if (len >= PAGE_TITLE_MAX) len = PAGE_TITLE_MAX - 1;
                    memcpy(current_title, buffer_title, len);
                    current_title[len] = '\0';
                }
            }

            char *text_open = strstr(line, "<text");
            if (text_open) {
                char *start = strchr(text_open, '>');
                if (!start) {
                    inside_text = 1;
                    continue;
                }
                start++;
                char *close = strstr(start, "</text>");
                if (close) {
                    text_buffer_append(&buffer, start, (size_t)(close - start));
                    text_buffer_append(&buffer, "\n", 1);
                    inside_text = 0;
                } else {
                    text_buffer_append(&buffer, start, strlen(start));
                    text_buffer_append(&buffer, "\n", 1);
                    inside_text = 1;
                }
            }
        } else {
            char *close = strstr(line, "</text>");
            if (close) {
                text_buffer_append(&buffer, line, (size_t)(close - line));
                text_buffer_append(&buffer, "\n", 1);
                inside_text = 0;
            } else {
                text_buffer_append(&buffer, line, strlen(line));
                text_buffer_append(&buffer, "\n", 1);
            }
        }

        if (strstr(line, "</page>") != NULL) {
            text_buffer_terminate(&buffer);
            const char *title = current_title[0] ? current_title : "<NO-TITLE>";
            if (buffer.length > 0) {
                extract_isbns_from_text(title, buffer.data, buffer.length, out);
            }
            text_buffer_reset(&buffer);
            inside_page = 0;
            inside_text = 0;
            current_title[0] = '\0';
        }
    }

    free(line);
    text_buffer_free(&buffer);
    if (close_out && out) {
        fclose(out);
    }
    fclose(dump);
}

static void run_isbn_extract_with_hits(const char *dump_path, const char *hits_path, FILE *hits_fp, const char *output_path) {
    FILE *dump = fopen(dump_path, "r");
    if (!dump) {
        fprintf(stderr, "Failed to open dump file %s\n", dump_path);
        exit(EXIT_FAILURE);
    }

    HitReader reader;
    int close_reader_fp = 0;
    if (hits_fp) {
        rewind(hits_fp);
        hit_reader_init_file(&reader, hits_fp);
    } else {
        hit_reader_init_path(&reader, hits_path);
        close_reader_fp = 1;
    }

    HitList page_hits;
    hit_list_init(&page_hits);

    TextBuffer text_buffer;
    text_buffer_init(&text_buffer);

    FILE *out = NULL;
    int close_out = 0;
    if (output_path) {
        out = fopen(output_path, "w");
        if (!out) {
            fprintf(stderr, "Failed to create output file %s\n", output_path);
            hit_reader_close(&reader, close_reader_fp);
            hit_list_free(&page_hits);
            text_buffer_free(&text_buffer);
            fclose(dump);
            exit(EXIT_FAILURE);
        }
        close_out = 1;
    } else {
        out = stdout;
    }

    fprintf(out, "# title\ttemplate\thit_offset\tkind\tnormalized\traw\tvalid\tcontext\n");

    char *line = NULL;
    size_t cap = 0;
    char current_title[PAGE_TITLE_MAX];
    current_title[0] = '\0';
    int inside_page = 0;
    int inside_text = 0;
    int page_has_hits = 0;

    while (read_line_dynamic(dump, &line, &cap)) {
        trim_newline(line);

        if (!inside_page) {
            if (strstr(line, "<page>") != NULL) {
                inside_page = 1;
                inside_text = 0;
                page_has_hits = 0;
                current_title[0] = '\0';
                hit_list_reset(&page_hits);
                text_buffer_reset(&text_buffer);
            }
            continue;
        }

        if (!inside_text) {
            char title_buffer[PAGE_TITLE_MAX];
            extract_text_between(line, "<title>", "</title>", title_buffer, sizeof(title_buffer));
            if (title_buffer[0]) {
                size_t len = strlen(title_buffer);
                if (len >= PAGE_TITLE_MAX) {
                    len = PAGE_TITLE_MAX - 1;
                }
                memcpy(current_title, title_buffer, len);
                current_title[len] = '\0';
                collect_hits_for_title(&reader, current_title, &page_hits);
                page_has_hits = (page_hits.size > 0);
            }

            char *text_open = strstr(line, "<text");
            if (text_open) {
                char *start = strchr(text_open, '>');
                if (!start) {
                    inside_text = 1;
                    continue;
                }
                start++;
                char *close = strstr(start, "</text>");
                if (close) {
                    if (page_has_hits) {
                        text_buffer_append(&text_buffer, start, (size_t)(close - start));
                    }
                    inside_text = 0;
                } else {
                    if (page_has_hits) {
                        text_buffer_append(&text_buffer, start, strlen(start));
                    }
                    inside_text = 1;
                }
            }
        } else {
            char *close = strstr(line, "</text>");
            if (close) {
                if (page_has_hits) {
                    text_buffer_append(&text_buffer, line, (size_t)(close - line));
                }
                inside_text = 0;
            } else {
                if (page_has_hits) {
                    text_buffer_append(&text_buffer, line, strlen(line));
                }
            }
        }

        if (strstr(line, "</page>") != NULL) {
            if (page_has_hits) {
                text_buffer_terminate(&text_buffer);
                process_page_hits(current_title, &text_buffer, &page_hits, out);
            }
            inside_page = 0;
            inside_text = 0;
            current_title[0] = '\0';
        }
    }

    free(line);
    if (close_out && out) {
        fclose(out);
    }
    fclose(dump);
    hit_reader_close(&reader, close_reader_fp);
    hit_list_free(&page_hits);
    text_buffer_free(&text_buffer);
}

static void run_isbn_config(const char *summary_path, size_t min_count, const char *output_path) {
    FILE *in = fopen(summary_path, "r");
    if (!in) {
        fprintf(stderr, "Failed to open summary file %s\n", summary_path);
        exit(EXIT_FAILURE);
    }

    TemplateStats stats;
    stats_init(&stats);

    char buffer[65536];
    int seen_summary = 0;

    while (fgets(buffer, sizeof(buffer), in)) {
        trim_newline(buffer);
        if (!seen_summary) {
            if (strcmp(buffer, "#SUMMARY") == 0) {
                seen_summary = 1;
            }
            continue;
        }
        if (!buffer[0]) {
            continue;
        }
        size_t len = strlen(buffer);
        while (len > 0 && isspace((unsigned char)buffer[len - 1])) {
            buffer[--len] = '\0';
        }
        if (len == 0) {
            continue;
        }
        size_t num_start = len;
        while (num_start > 0 && isdigit((unsigned char)buffer[num_start - 1])) {
            num_start--;
        }
        if (num_start == len) {
            continue; /* no trailing digits */
        }
        char *count_str = buffer + num_start;
        if (num_start == 0) {
            continue; /* missing name */
        }
        size_t name_end = num_start;
        while (name_end > 0 && isspace((unsigned char)buffer[name_end - 1])) {
            buffer[--name_end] = '\0';
        }
        if (name_end == 0) {
            continue;
        }
        buffer[name_end] = '\0';
        size_t count = 0;
        if (!parse_size(count_str, &count)) {
            continue;
        }
        size_t idx = stats_find(&stats, buffer);
        if (stats.items[idx].count < count) {
            stats.items[idx].count = count;
        }
    }

    fclose(in);

    if (!seen_summary) {
        fprintf(stderr, "Summary marker (#SUMMARY) not found in %s\n", summary_path);
        stats_free(&stats);
        exit(EXIT_FAILURE);
    }

    if (stats.size == 0) {
        fprintf(stderr, "No template counts parsed from %s\n", summary_path);
        stats_free(&stats);
        exit(EXIT_FAILURE);
    }

    qsort(stats.items, stats.size, sizeof(TemplateCount), compare_counts_desc);

    FILE *out = fopen(output_path, "w");
    if (!out) {
        fprintf(stderr, "Failed to create output file %s\n", output_path);
        stats_free(&stats);
        exit(EXIT_FAILURE);
    }

    fprintf(out, "# ISBN template whitelist generated by wikiscanner\n");
    fprintf(out, "# Source summary: %s\n", summary_path);
    fprintf(out, "# Minimum count: %zu\n\n", min_count);
    fprintf(out, "# template\tcount\n");

    for (size_t i = 0; i < stats.size; ++i) {
        if (stats.items[i].count < min_count) {
            continue;
        }
        fprintf(out, "%s\t%zu\n", stats.items[i].name, stats.items[i].count);
    }

    fclose(out);
    stats_free(&stats);
}

static int compare_article_index(const void *a, const void *b) {
    const ArticleIndex *ai = (const ArticleIndex *)a;
    const ArticleIndex *bi = (const ArticleIndex *)b;
    return strncmp(ai->title, bi->title, INDEX_TITLE_LEN);
}

static void run_indexer(const char *dump_path, const char *index_path) {
    FILE *fp = fopen(dump_path, "r");
    if (!fp) { perror("fopen dump"); exit(1); }
    
    FILE *idx_fp = fopen(index_path, "wb");
    if (!idx_fp) { perror("fopen index"); exit(1); }

    char *line = NULL;
    size_t cap = 0;
    
    size_t capacity = 1024 * 1024;
    size_t count = 0;
    ArticleIndex *indices = malloc(capacity * sizeof(ArticleIndex));
    if (!indices) { fprintf(stderr, "OOM\n"); exit(1); }

    int64_t current_page_offset = -1;
    char current_title[INDEX_TITLE_LEN] = {0};
    int inside_page = 0;
    int current_ns = -1;
    
    while (1) {
        int64_t offset = ftello(fp);
        if (read_line_dynamic(fp, &line, &cap) == 0) break;
        
        if (!inside_page) {
            if (strstr(line, "<page>")) {
                inside_page = 1;
                current_page_offset = offset;
                current_title[0] = '\0';
                current_ns = -1;
            }
        } else {
            if (strstr(line, "<title>")) {
                char buf[PAGE_TITLE_MAX];
                extract_text_between(line, "<title>", "</title>", buf, sizeof(buf));
                strncpy(current_title, buf, INDEX_TITLE_LEN - 1);
            }
            if (strstr(line, "<ns>")) {
                char buf[32];
                extract_text_between(line, "<ns>", "</ns>", buf, sizeof(buf));
                current_ns = atoi(buf);
            }
            if (strstr(line, "</page>")) {
                if (current_title[0] && current_ns == 0) {
                    if (count >= capacity) {
                        capacity *= 2;
                        indices = realloc(indices, capacity * sizeof(ArticleIndex));
                        if (!indices) { fprintf(stderr, "OOM realloc\n"); exit(1); }
                    }
                    strncpy(indices[count].title, current_title, INDEX_TITLE_LEN);
                    indices[count].offset = current_page_offset;
                    indices[count].length = ftello(fp) - current_page_offset;
                    count++;
                }
                inside_page = 0;
            }
        }
    }
    
    printf("Sorting %zu articles...\n", count);
    qsort(indices, count, sizeof(ArticleIndex), compare_article_index);
    
    printf("Writing index...\n");
    fwrite(indices, sizeof(ArticleIndex), count, idx_fp);
    
    free(indices);
    free(line);
    fclose(fp);
    fclose(idx_fp);
}

static void run_get(const char *dump_path, const char *index_path, const char *initial_title) {
    char current_title[PAGE_TITLE_MAX];
    strncpy(current_title, initial_title, PAGE_TITLE_MAX - 1);
    current_title[PAGE_TITLE_MAX - 1] = '\0';

    int redirects_followed = 0;
    const int MAX_REDIRECTS = 5;

    while (redirects_followed < MAX_REDIRECTS) {
        FILE *idx_fp = fopen(index_path, "rb");
        if (!idx_fp) { perror("fopen index"); exit(1); }
        
        fseek(idx_fp, 0, SEEK_END);
        long fileSize = ftell(idx_fp);
        size_t count = fileSize / sizeof(ArticleIndex);
        
        size_t left = 0;
        size_t right = count;
        int64_t found_offset = -1;
        int64_t found_length = 0;
        
        ArticleIndex tmp;
        
        /* First attempt: direct search */
        while (left < right) {
            size_t mid = left + (right - left) / 2;
            fseek(idx_fp, mid * sizeof(ArticleIndex), SEEK_SET);
            if (fread(&tmp, sizeof(ArticleIndex), 1, idx_fp) != 1) break;
            
            int cmp = strncmp(tmp.title, current_title, INDEX_TITLE_LEN);
            if (cmp < 0) {
                left = mid + 1;
            } else if (cmp > 0) {
                right = mid;
            } else {
                found_offset = tmp.offset;
                found_length = tmp.length;
                break;
            }
        }

        /* Second attempt: try escaping HTML entities (e.g. & -> &amp;) */
        if (found_offset == -1) {
             char escaped_title[PAGE_TITLE_MAX];
             size_t i=0, j=0;
             while (current_title[i] && j < PAGE_TITLE_MAX - 7) {
                 if (current_title[i] == '&') { strcpy(escaped_title+j, "&amp;"); j+=5; }
                 else if (current_title[i] == '"') { strcpy(escaped_title+j, "&quot;"); j+=6; }
                 else escaped_title[j++] = current_title[i];
                 i++;
             }
             escaped_title[j] = '\0';
             
             if (strcmp(escaped_title, current_title) != 0) {
                 left = 0;
                 right = count;
                 while (left < right) {
                     size_t mid = left + (right - left) / 2;
                     fseek(idx_fp, mid * sizeof(ArticleIndex), SEEK_SET);
                     if (fread(&tmp, sizeof(ArticleIndex), 1, idx_fp) != 1) break;
                     
                     int cmp = strncmp(tmp.title, escaped_title, INDEX_TITLE_LEN);
                     if (cmp < 0) {
                         left = mid + 1;
                     } else if (cmp > 0) {
                         right = mid;
                     } else {
                         found_offset = tmp.offset;
                         found_length = tmp.length;
                         break;
                     }
                 }
             }
        }
        
        fclose(idx_fp);
        
        if (found_offset != -1) {
            FILE *dump_fp = fopen(dump_path, "r");
            if (!dump_fp) { perror("fopen dump"); exit(1); }
            fseeko(dump_fp, found_offset, SEEK_SET);
            
            char *buf = malloc(found_length + 1);
            if (!buf) { fprintf(stderr, "OOM\n"); exit(1); }
            fread(buf, 1, found_length, dump_fp);
            buf[found_length] = '\0';
            fclose(dump_fp);
            
            char *text_start = strstr(buf, "<text");
            char *actual_text = buf;
            
            if (text_start) {
                text_start = strchr(text_start, '>');
                if (text_start) {
                    text_start++;
                    char *text_end = strstr(text_start, "</text>");
                    if (text_end) {
                        *text_end = '\0';
                        actual_text = text_start;
                    }
                }
            }

            /* Check for redirect */
            char *p = actual_text;
            while (*p && isspace((unsigned char)*p)) p++;

            int is_redirect = 0;
            if (starts_with_case_insensitive(p, "#REDIRECT")) {
                p += 9;
                is_redirect = 1;
            } else if (starts_with_case_insensitive(p, "#WEITERLEITUNG")) {
                p += 14;
                is_redirect = 1;
            } else if (starts_with_case_insensitive(p, "REDIRECT")) {
                p += 8;
                is_redirect = 1;
            } else if (starts_with_case_insensitive(p, "WEITERLEITUNG")) {
                p += 13;
                is_redirect = 1;
            }

            if (is_redirect) {
                char *open_bracket = strstr(p, "[[");
                if (open_bracket) {
                    open_bracket += 2;
                    char *close_bracket = strstr(open_bracket, "]]");
                    if (close_bracket) {
                        char *pipe = strchr(open_bracket, '|');
                        if (pipe && pipe < close_bracket) {
                            close_bracket = pipe;
                        }
                        size_t len = close_bracket - open_bracket;
                        if (len >= PAGE_TITLE_MAX) len = PAGE_TITLE_MAX - 1;
                        
                        char new_title[PAGE_TITLE_MAX];
                        memcpy(new_title, open_bracket, len);
                        new_title[len] = '\0';
                        
                        strncpy(current_title, new_title, PAGE_TITLE_MAX - 1);
                        current_title[PAGE_TITLE_MAX - 1] = '\0';
                        
                        free(buf);
                        redirects_followed++;
                        continue;
                    }
                } else {
                    /* Try to parse plain text redirect (e.g. from parsed dump) */
                    while (*p && isspace((unsigned char)*p)) p++;
                    char *end = p;
                    while (*end && *end != '\n') end++;
                    
                    size_t len = end - p;
                    if (len > 0) {
                         if (len >= PAGE_TITLE_MAX) len = PAGE_TITLE_MAX - 1;
                         char new_title[PAGE_TITLE_MAX];
                         memcpy(new_title, p, len);
                         new_title[len] = '\0';
                         
                         /* Trim trailing spaces */
                         while (len > 0 && isspace((unsigned char)new_title[len-1])) {
                             new_title[--len] = '\0';
                         }
                         
                         strncpy(current_title, new_title, PAGE_TITLE_MAX - 1);
                         current_title[PAGE_TITLE_MAX - 1] = '\0';
                         
                         free(buf);
                         redirects_followed++;
                         continue;
                    }
                }
            }

            printf("%s\n", actual_text);
            free(buf);
            return;

        } else {
            fprintf(stderr, "Article '%s' not found.\n", current_title);
            return;
        }
    }
    fprintf(stderr, "Too many redirects.\n");
}

static void run_search(const char *dump_path, const char *query) {
    FILE *fp = fopen(dump_path, "r");
    if (!fp) { perror("fopen dump"); exit(1); }
    
    char *line = NULL;
    size_t cap = 0;
    char current_title[PAGE_TITLE_MAX] = {0};
    int inside_page = 0;
    int match_found_in_page = 0;
    int current_ns = -1;
    
    while (read_line_dynamic(fp, &line, &cap)) {
        if (!inside_page) {
            if (strstr(line, "<page>")) {
                inside_page = 1;
                match_found_in_page = 0;
                current_title[0] = '\0';
                current_ns = -1;
            }
        } else {
            if (strstr(line, "<title>")) {
                char buf[PAGE_TITLE_MAX];
                extract_text_between(line, "<title>", "</title>", buf, sizeof(buf));
                strncpy(current_title, buf, PAGE_TITLE_MAX - 1);
            }
            if (strstr(line, "<ns>")) {
                char buf[32];
                extract_text_between(line, "<ns>", "</ns>", buf, sizeof(buf));
                current_ns = atoi(buf);
            }
            
            if (strstr(line, query)) {
                match_found_in_page = 1;
            }
            
            if (strstr(line, "</page>")) {
                if (match_found_in_page && current_title[0] && current_ns == 0) {
                    printf("%s\n", current_title);
                }
                inside_page = 0;
            }
        }
    }
    free(line);
    fclose(fp);
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "-isbnlocator") == 0) {
        if (argc != 3) {
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
        run_isbn_locator(argv[2], NULL);
        return EXIT_SUCCESS;
    }
    if (argc >= 2 && strcmp(argv[1], "-isbnconfig") == 0) {
        if (argc != 5) {
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
        size_t min_count = 0;
        if (!parse_size(argv[3], &min_count)) {
            fprintf(stderr, "Invalid minimum count: %s\n", argv[3]);
            return EXIT_FAILURE;
        }
        run_isbn_config(argv[2], min_count, argv[4]);
        return EXIT_SUCCESS;
    }
    if (argc >= 2 && strcmp(argv[1], "-isbnextract") == 0) {
        if (argc == 3 || argc == 4) {
            const char *dump_path = argv[2];
            const char *output_path = (argc == 4) ? argv[3] : NULL;
            run_isbn_extract_auto(dump_path, output_path);
            return EXIT_SUCCESS;
        }
        if (argc == 5) {
            run_isbn_extract_with_hits(argv[2], argv[3], NULL, argv[4]);
            return EXIT_SUCCESS;
        }
        print_usage(argv[0]);
        return EXIT_SUCCESS;
    }
    if (argc >= 2 && strcmp(argv[1], "-index") == 0) {
        if (argc != 4) {
            fprintf(stderr, "Usage: %s -index <dump.xml> <index.bin>\n", argv[0]);
            return EXIT_FAILURE;
        }
        run_indexer(argv[2], argv[3]);
        return EXIT_SUCCESS;
    }
    if (argc >= 2 && strcmp(argv[1], "-get") == 0) {
        if (argc != 5) {
            fprintf(stderr, "Usage: %s -get <dump.xml> <index.bin> <title>\n", argv[0]);
            return EXIT_FAILURE;
        }
        run_get(argv[2], argv[3], argv[4]);
        return EXIT_SUCCESS;
    }
    if (argc >= 2 && strcmp(argv[1], "-search") == 0) {
        if (argc != 4) {
            fprintf(stderr, "Usage: %s -search <dump.xml> <query>\n", argv[0]);
            return EXIT_FAILURE;
        }
        run_search(argv[2], argv[3]);
        return EXIT_SUCCESS;
    }
    print_usage(argv[0]);
    return EXIT_FAILURE;
}
