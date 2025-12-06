#include "scanner_util.h"

#include <string.h>
#include <ctype.h>

char *dup_string(const char *src) {
    size_t len = strlen(src) + 1;
    char *dst = malloc(len);
    if (!dst) {
        fprintf(stderr, "Out of memory while duplicating string.\n");
        exit(EXIT_FAILURE);
    }
    memcpy(dst, src, len);
    return dst;
}

void stack_init(TemplateStack *stack) {
    stack->frames = malloc(INITIAL_STACK_CAP * sizeof(TemplateFrame));
    if (!stack->frames) {
        fprintf(stderr, "Out of memory while allocating template stack.\n");
        exit(EXIT_FAILURE);
    }
    stack->capacity = INITIAL_STACK_CAP;
    stack->size = 0;
}

void stack_free(TemplateStack *stack) {
    free(stack->frames);
    stack->frames = NULL;
    stack->capacity = 0;
    stack->size = 0;
}

void stack_push(TemplateStack *stack, const char *name) {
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

void stack_pop(TemplateStack *stack) {
    if (stack->size > 0) {
        stack->size--;
    }
}

const char *stack_top(const TemplateStack *stack) {
    if (stack->size == 0) {
        return "<PLAIN>";
    }
    return stack->frames[stack->size - 1].name;
}

void stats_init(TemplateStats *stats) {
    stats->items = malloc(INITIAL_COUNT_CAP * sizeof(TemplateCount));
    if (!stats->items) {
        fprintf(stderr, "Out of memory while allocating template stats.\n");
        exit(EXIT_FAILURE);
    }
    stats->capacity = INITIAL_COUNT_CAP;
    stats->size = 0;
}

void stats_free(TemplateStats *stats) {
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

size_t stats_find(TemplateStats *stats, const char *name) {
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

void stats_increment(TemplateStats *stats, const char *name) {
    size_t idx = stats_find(stats, name);
    stats->items[idx].count++;
}

int compare_counts_desc(const void *a, const void *b) {
    const TemplateCount *ca = (const TemplateCount *)a;
    const TemplateCount *cb = (const TemplateCount *)b;
    if (cb->count > ca->count) {
        return 1;
    } else if (cb->count < ca->count) {
        return -1;
    }
    return strcmp(ca->name, cb->name);
}

void trim_newline(char *line) {
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
}

int read_line_dynamic(FILE *fp, char **line, size_t *cap) {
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

void hit_list_init(HitList *list) {
    list->items = malloc(INITIAL_HIT_CAP * sizeof(HitEntry));
    if (!list->items) {
        fprintf(stderr, "Out of memory while allocating hit list.\n");
        exit(EXIT_FAILURE);
    }
    list->capacity = INITIAL_HIT_CAP;
    list->size = 0;
}

void hit_list_reset(HitList *list) {
    list->size = 0;
}

void hit_list_push(HitList *list, const HitEntry *entry) {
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

void hit_list_free(HitList *list) {
    free(list->items);
    list->items = NULL;
    list->capacity = 0;
    list->size = 0;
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

void text_buffer_init(TextBuffer *buf) {
    buf->capacity = TEXT_BUFFER_INITIAL;
    buf->data = malloc(buf->capacity);
    if (!buf->data) {
        fprintf(stderr, "Out of memory while allocating text buffer.\n");
        exit(EXIT_FAILURE);
    }
    buf->length = 0;
}

void text_buffer_reset(TextBuffer *buf) {
    buf->length = 0;
}

void text_buffer_append(TextBuffer *buf, const char *data, size_t len) {
    if (len == 0) {
        return;
    }
    text_buffer_ensure_capacity(buf, buf->length + len + 1);
    memcpy(buf->data + buf->length, data, len);
    buf->length += len;
}

void text_buffer_terminate(TextBuffer *buf) {
    text_buffer_ensure_capacity(buf, buf->length + 1);
    buf->data[buf->length] = '\0';
}

void text_buffer_free(TextBuffer *buf) {
    free(buf->data);
    buf->data = NULL;
    buf->capacity = 0;
    buf->length = 0;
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

void hit_reader_init_path(HitReader *reader, const char *path) {
    reader->fp = fopen(path, "r");
    if (!reader->fp) {
        fprintf(stderr, "Failed to open hits file %s\n", path);
        exit(EXIT_FAILURE);
    }
    reader->line = NULL;
    reader->cap = 0;
    reader->has_current = hit_reader_next(reader, &reader->current);
}

void hit_reader_init_file(HitReader *reader, FILE *fp) {
    reader->fp = fp;
    reader->line = NULL;
    reader->cap = 0;
    reader->has_current = hit_reader_next(reader, &reader->current);
}

void hit_reader_close(HitReader *reader, int close_fp) {
    if (close_fp && reader->fp) {
        fclose(reader->fp);
    }
    free(reader->line);
    reader->line = NULL;
    reader->cap = 0;
    reader->fp = NULL;
    reader->has_current = 0;
}

void collect_hits_for_title(HitReader *reader, const char *title, HitList *list) {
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

int parse_size(const char *text, size_t *value) {
    char *end = NULL;
    unsigned long long parsed = strtoull(text, &end, 10);
    if (!end || *end != '\0') {
        return 0;
    }
    *value = (size_t)parsed;
    return 1;
}

int starts_with_case_insensitive(const char *s, const char *prefix) {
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

void extract_text_between(const char *src, const char *open, const char *close, char *out, size_t cap) {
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

void copy_trimmed(const char *src, size_t len, char *dest, size_t cap) {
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
