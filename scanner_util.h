#ifndef SCANNER_UTIL_H
#define SCANNER_UTIL_H

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <stddef.h>

#define INITIAL_STACK_CAP 32
#define INITIAL_COUNT_CAP 64
#define TEMPLATE_NAME_MAX 128
#define PAGE_TITLE_MAX 512
#define INITIAL_HIT_CAP 16
#define INITIAL_OUTPUT_CAP 32
#define TEXT_BUFFER_INITIAL 4096
#define WINDOW_BEFORE 1024
#define WINDOW_AFTER 1024
#define INDEX_TITLE_LEN 256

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
    char *data;
    size_t length;
    size_t capacity;
} TextBuffer;

typedef struct {
    FILE *fp;
    char *line;
    size_t cap;
    HitEntry current;
    int has_current;
} HitReader;

typedef struct {
    char title[INDEX_TITLE_LEN];
    int64_t offset;
    int64_t length;
} ArticleIndex;

char *dup_string(const char *src);

void stack_init(TemplateStack *stack);
void stack_free(TemplateStack *stack);
void stack_push(TemplateStack *stack, const char *name);
void stack_pop(TemplateStack *stack);
const char *stack_top(const TemplateStack *stack);

void stats_init(TemplateStats *stats);
void stats_free(TemplateStats *stats);
size_t stats_find(TemplateStats *stats, const char *name);
void stats_increment(TemplateStats *stats, const char *name);
int compare_counts_desc(const void *a, const void *b);

void trim_newline(char *line);
int read_line_dynamic(FILE *fp, char **line, size_t *cap);

void hit_list_init(HitList *list);
void hit_list_reset(HitList *list);
void hit_list_push(HitList *list, const HitEntry *entry);
void hit_list_free(HitList *list);

void text_buffer_init(TextBuffer *buf);
void text_buffer_reset(TextBuffer *buf);
void text_buffer_append(TextBuffer *buf, const char *data, size_t len);
void text_buffer_terminate(TextBuffer *buf);
void text_buffer_free(TextBuffer *buf);

void hit_reader_init_path(HitReader *reader, const char *path);
void hit_reader_init_file(HitReader *reader, FILE *fp);
void hit_reader_close(HitReader *reader, int close_fp);
void collect_hits_for_title(HitReader *reader, const char *title, HitList *list);

int parse_size(const char *text, size_t *value);

int starts_with_case_insensitive(const char *s, const char *prefix);
void extract_text_between(const char *src, const char *open, const char *close, char *out, size_t cap);
void copy_trimmed(const char *src, size_t len, char *dest, size_t cap);

#endif
