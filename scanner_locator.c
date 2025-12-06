#include "scanner_locator.h"

#include "isbn_parse.h"
#include "scanner_util.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    TemplateStack stack;
    TemplateStats stats;
    char current_title[PAGE_TITLE_MAX];
    size_t text_offset;
    int within_text;
    int matching_text;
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
            return;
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
            return;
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

void run_isbn_locator(const char *path, FILE *out_stream) {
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
