#include "scanner_extract.h"

#include "isbn_parse.h"
#include "scanner_util.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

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
        return 1;
    }
    return 0;
}

static int is_suspicious_fractional(const char *raw) {
    if (!raw) return 0;
    const char *slash = strchr(raw, '/');
    if (!slash) return 0;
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

static void emit_isbn_record(FILE *out, const char *title, const char *context, size_t offset, const char *normalized,
                             const char *raw, int is_valid) {
    const char *kind = (strlen(normalized) == 13) ? "ISBN13" : "ISBN10";
    fprintf(out, "%s\t%s\t%zu\t%s\t%s\t%s\t%c\t%s\n", title, context, offset, kind, normalized,
            raw && raw[0] ? raw : normalized, is_valid ? '1' : '0', context);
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

void run_isbn_extract_auto(const char *dump_path, const char *output_path) {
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

void run_isbn_extract_with_hits(const char *dump_path, const char *hits_path, FILE *hits_fp, const char *output_path) {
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
