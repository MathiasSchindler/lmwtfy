#include "scanner_template.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "scanner_util.h"

#define TPL_NAME_MAX 256
#define PARAM_NAME_MAX 256
#define PARAM_VALUE_MAX 8192
#define MAX_NS_FILTER 64
#define MAX_COMPACT_PARAMS 64
#define COMPACT_INITIAL_ROWS 65536

typedef struct {
    int namespaces[MAX_NS_FILTER];
    int count;
    int all;
} NamespaceFilter;

typedef struct {
    char *article;
    int occurrence;
    char *values[MAX_COMPACT_PARAMS];
} CompactRow;

typedef struct {
    char *param_names[MAX_COMPACT_PARAMS];
    int param_count;
    CompactRow *rows;
    size_t row_count;
    size_t row_capacity;
} CompactData;

typedef struct {
    char *name;
    int count;
} OccurrenceEntry;

typedef struct {
    OccurrenceEntry *items;
    size_t size;
    size_t capacity;
} OccurrenceTracker;

static void ns_filter_init_default(NamespaceFilter *filter) {
    filter->count = 1;
    filter->namespaces[0] = 0;
    filter->all = 0;
}

static void ns_filter_set_all(NamespaceFilter *filter) {
    filter->count = 0;
    filter->all = 1;
}

static int ns_filter_parse(NamespaceFilter *filter, const char *spec) {
    if (strcmp(spec, "all") == 0) {
        ns_filter_set_all(filter);
        return 1;
    }

    filter->all = 0;
    filter->count = 0;

    const char *p = spec;
    while (*p && filter->count < MAX_NS_FILTER) {
        while (*p == ',' || *p == ' ') {
            p++;
        }
        if (!*p) {
            break;
        }
        char *end = NULL;
        long val = strtol(p, &end, 10);
        if (end == p) {
            fprintf(stderr, "Invalid namespace specification: %s\n", spec);
            return 0;
        }
        filter->namespaces[filter->count++] = (int)val;
        p = end;
    }

    if (filter->count == 0) {
        fprintf(stderr, "No valid namespaces in specification: %s\n", spec);
        return 0;
    }
    return 1;
}

static int ns_filter_accepts(const NamespaceFilter *filter, int ns) {
    if (filter->all) {
        return 1;
    }
    for (int i = 0; i < filter->count; ++i) {
        if (filter->namespaces[i] == ns) {
            return 1;
        }
    }
    return 0;
}

static void compact_init(CompactData *cd) {
    cd->param_count = 0;
    for (int i = 0; i < MAX_COMPACT_PARAMS; ++i) {
        cd->param_names[i] = NULL;
    }
    cd->row_capacity = COMPACT_INITIAL_ROWS;
    cd->rows = malloc(cd->row_capacity * sizeof(CompactRow));
    if (!cd->rows) {
        fprintf(stderr, "Out of memory allocating compact rows.\n");
        exit(EXIT_FAILURE);
    }
    cd->row_count = 0;
}

static int compact_get_param_index(CompactData *cd, const char *name) {
    for (int i = 0; i < cd->param_count; ++i) {
        if (strcmp(cd->param_names[i], name) == 0) {
            return i;
        }
    }
    if (cd->param_count >= MAX_COMPACT_PARAMS) {
        fprintf(stderr, "Warning: Too many parameters, ignoring '%s'\n", name);
        return -1;
    }
    cd->param_names[cd->param_count] = dup_string(name);
    return cd->param_count++;
}

static CompactRow *compact_add_row(CompactData *cd, const char *article, int occurrence) {
    if (cd->row_count >= cd->row_capacity) {
        size_t new_capacity = cd->row_capacity * 2;
        CompactRow *rows = realloc(cd->rows, new_capacity * sizeof(CompactRow));
        if (!rows) {
            fprintf(stderr, "Out of memory growing compact rows.\n");
            exit(EXIT_FAILURE);
        }
        cd->rows = rows;
        cd->row_capacity = new_capacity;
    }
    CompactRow *row = &cd->rows[cd->row_count++];
    row->article = dup_string(article);
    row->occurrence = occurrence;
    for (int i = 0; i < MAX_COMPACT_PARAMS; ++i) {
        row->values[i] = NULL;
    }
    return row;
}

static void compact_set_value(CompactRow *row, int param_idx, const char *value) {
    if (param_idx < 0 || param_idx >= MAX_COMPACT_PARAMS) {
        return;
    }
    free(row->values[param_idx]);
    row->values[param_idx] = dup_string(value);
}

static void compact_free(CompactData *cd) {
    for (int i = 0; i < cd->param_count; ++i) {
        free(cd->param_names[i]);
    }
    for (size_t i = 0; i < cd->row_count; ++i) {
        free(cd->rows[i].article);
        for (int j = 0; j < MAX_COMPACT_PARAMS; ++j) {
            free(cd->rows[i].values[j]);
        }
    }
    free(cd->rows);
    cd->rows = NULL;
    cd->row_capacity = 0;
    cd->row_count = 0;
    cd->param_count = 0;
}

static void occurrence_tracker_init(OccurrenceTracker *tracker) {
    tracker->capacity = 64;
    tracker->items = malloc(tracker->capacity * sizeof(OccurrenceEntry));
    if (!tracker->items) {
        fprintf(stderr, "Out of memory allocating occurrence tracker.\n");
        exit(EXIT_FAILURE);
    }
    tracker->size = 0;
}

static void occurrence_tracker_reset(OccurrenceTracker *tracker) {
    for (size_t i = 0; i < tracker->size; ++i) {
        free(tracker->items[i].name);
        tracker->items[i].name = NULL;
        tracker->items[i].count = 0;
    }
    tracker->size = 0;
}

static void occurrence_tracker_free(OccurrenceTracker *tracker) {
    occurrence_tracker_reset(tracker);
    free(tracker->items);
    tracker->items = NULL;
    tracker->capacity = 0;
}

static int occurrence_tracker_next(OccurrenceTracker *tracker, const char *template_name) {
    for (size_t i = 0; i < tracker->size; ++i) {
        if (strcmp(tracker->items[i].name, template_name) == 0) {
            return ++tracker->items[i].count;
        }
    }
    if (tracker->size == tracker->capacity) {
        size_t new_capacity = tracker->capacity * 2;
        OccurrenceEntry *items = realloc(tracker->items, new_capacity * sizeof(OccurrenceEntry));
        if (!items) {
            fprintf(stderr, "Out of memory growing occurrence tracker.\n");
            exit(EXIT_FAILURE);
        }
        tracker->items = items;
        tracker->capacity = new_capacity;
    }
    tracker->items[tracker->size].name = dup_string(template_name);
    tracker->items[tracker->size].count = 1;
    tracker->size++;
    return 1;
}

static void write_escaped(FILE *out, const char *str) {
    for (const char *p = str; *p; ++p) {
        switch (*p) {
            case '\t':
                fputs("\\t", out);
                break;
            case '\n':
                fputs("\\n", out);
                break;
            case '\r':
                fputs("\\r", out);
                break;
            case '\\':
                fputs("\\\\", out);
                break;
            default:
                fputc(*p, out);
                break;
        }
    }
}

static void trim_whitespace(char *str) {
    char *start = str;
    while (*start && isspace((unsigned char)*start)) {
        start++;
    }
    char *end = start + strlen(start);
    while (end > start && isspace((unsigned char)*(end - 1))) {
        end--;
    }
    size_t len = (size_t)(end - start);
    if (start != str) {
        memmove(str, start, len);
    }
    str[len] = '\0';
}

static void normalize_template_name(char *name) {
    trim_whitespace(name);
    if (name[0] && islower((unsigned char)name[0])) {
        name[0] = (char)toupper((unsigned char)name[0]);
    }
}

typedef struct {
    const char *text;
    size_t length;
    size_t pos;
} ParseContext;

static size_t find_template_end(ParseContext *ctx, size_t start) {
    int depth = 2;
    size_t i = start;

    while (i < ctx->length && depth > 0) {
        if (i + 1 < ctx->length) {
            if (ctx->text[i] == '{' && ctx->text[i + 1] == '{') {
                depth += 2;
                i += 2;
                continue;
            }
            if (ctx->text[i] == '}' && ctx->text[i + 1] == '}') {
                depth -= 2;
                i += 2;
                continue;
            }
            if (ctx->text[i] == '[' && ctx->text[i + 1] == '[') {
                depth++;
                i += 2;
                continue;
            }
            if (ctx->text[i] == ']' && ctx->text[i + 1] == ']') {
                if (depth > 2) {
                    depth--;
                }
                i += 2;
                continue;
            }
        }
        i++;
    }
    return depth <= 0 ? i : ctx->length;
}

static size_t extract_param_value(const char *text, size_t length, size_t start, char *value, size_t value_cap) {
    size_t i = start;
    size_t out_len = 0;
    int template_depth = 0;
    int link_depth = 0;

    while (i < length) {
        if (i + 1 < length && text[i] == '{' && text[i + 1] == '{') {
            template_depth++;
            if (out_len + 2 < value_cap) {
                value[out_len++] = '{';
                value[out_len++] = '{';
            }
            i += 2;
            continue;
        }
        if (i + 1 < length && text[i] == '}' && text[i + 1] == '}') {
            if (template_depth > 0) {
                template_depth--;
                if (out_len + 2 < value_cap) {
                    value[out_len++] = '}';
                    value[out_len++] = '}';
                }
                i += 2;
                continue;
            }
            break;
        }
        if (i + 1 < length && text[i] == '[' && text[i + 1] == '[') {
            link_depth++;
            if (out_len + 2 < value_cap) {
                value[out_len++] = '[';
                value[out_len++] = '[';
            }
            i += 2;
            continue;
        }
        if (i + 1 < length && text[i] == ']' && text[i + 1] == ']') {
            if (link_depth > 0) {
                link_depth--;
            }
            if (out_len + 2 < value_cap) {
                value[out_len++] = ']';
                value[out_len++] = ']';
            }
            i += 2;
            continue;
        }
        if (text[i] == '|' && template_depth == 0 && link_depth == 0) {
            break;
        }
        if (out_len < value_cap - 1) {
            value[out_len++] = text[i];
        }
        i++;
    }

    value[out_len] = '\0';
    trim_whitespace(value);
    return i;
}

static int process_template(const char *title, const char *text, size_t start, size_t end,
                            const char *filter_template, FILE *out, TemplateStats *stats,
                            OccurrenceTracker *tracker, CompactData *compact) {
    if (start + 2 >= end) {
        return 0;
    }

    size_t i = start + 2;
    while (i < end && isspace((unsigned char)text[i])) {
        i++;
    }

    char template_name[TPL_NAME_MAX];
    size_t name_len = 0;
    while (i < end && name_len < TPL_NAME_MAX - 1) {
        if (text[i] == '|') {
            break;
        }
        if (i + 1 < end && text[i] == '}' && text[i + 1] == '}') {
            break;
        }
        template_name[name_len++] = text[i++];
    }
    template_name[name_len] = '\0';
    normalize_template_name(template_name);

    if (template_name[0] == '\0' || template_name[0] == '#') {
        return 0;
    }

    if (stats) {
        stats_increment(stats, template_name);
        return 0;
    }

    if (filter_template && strcasecmp(template_name, filter_template) != 0) {
        return 0;
    }

    if (text[i] != '|') {
        return 0;
    }

    int occurrence = occurrence_tracker_next(tracker, template_name);
    CompactRow *crow = NULL;
    if (compact) {
        crow = compact_add_row(compact, title, occurrence);
    }

    int param_index = 0;
    while (i < end) {
        if (text[i] == '|') {
            i++;
        } else if (i + 1 < end && text[i] == '}' && text[i + 1] == '}') {
            break;
        } else {
            i++;
            continue;
        }

        while (i < end && isspace((unsigned char)text[i])) {
            i++;
        }

        size_t scan = i;
        int found_equals = 0;
        int nested = 0;
        while (scan < end) {
            if (scan + 1 < end && text[scan] == '{' && text[scan + 1] == '{') {
                nested++;
                scan += 2;
                continue;
            }
            if (scan + 1 < end && text[scan] == '}' && text[scan + 1] == '}') {
                if (nested > 0) {
                    nested--;
                    scan += 2;
                    continue;
                }
                break;
            }
            if (scan + 1 < end && text[scan] == '[' && text[scan + 1] == '[') {
                nested++;
                scan += 2;
                continue;
            }
            if (scan + 1 < end && text[scan] == ']' && text[scan + 1] == ']') {
                if (nested > 0) {
                    nested--;
                }
                scan += 2;
                continue;
            }
            if (text[scan] == '|' && nested == 0) {
                break;
            }
            if (text[scan] == '=' && nested == 0) {
                found_equals = 1;
                break;
            }
            scan++;
        }

        if (found_equals) {
            char param_name[PARAM_NAME_MAX];
            size_t pn_len = 0;
            while (i < scan && pn_len < PARAM_NAME_MAX - 1) {
                param_name[pn_len++] = text[i++];
            }
            param_name[pn_len] = '\0';
            trim_whitespace(param_name);

            if (i < end && text[i] == '=') {
                i++;
            }

            char param_value[PARAM_VALUE_MAX];
            i = extract_param_value(text, end, i, param_value, PARAM_VALUE_MAX);
            if (param_value[0]) {
                if (compact) {
                    int pidx = compact_get_param_index(compact, param_name);
                    if (pidx >= 0) {
                        compact_set_value(crow, pidx, param_value);
                    }
                } else {
                    write_escaped(out, title);
                    fputc('\t', out);
                    write_escaped(out, template_name);
                    fputc('\t', out);
                    fprintf(out, "%d", occurrence);
                    fputc('\t', out);
                    write_escaped(out, param_name);
                    fputc('\t', out);
                    write_escaped(out, param_value);
                    fputc('\n', out);
                }
            }
        } else {
            param_index++;
            char param_value[PARAM_VALUE_MAX];
            i = extract_param_value(text, end, i, param_value, PARAM_VALUE_MAX);
            if (param_value[0]) {
                char param_name[32];
                snprintf(param_name, sizeof(param_name), "%d", param_index);
                if (compact) {
                    int pidx = compact_get_param_index(compact, param_name);
                    if (pidx >= 0) {
                        compact_set_value(crow, pidx, param_value);
                    }
                } else {
                    write_escaped(out, title);
                    fputc('\t', out);
                    write_escaped(out, template_name);
                    fputc('\t', out);
                    fprintf(out, "%d", occurrence);
                    fputc('\t', out);
                    write_escaped(out, param_name);
                    fputc('\t', out);
                    write_escaped(out, param_value);
                    fputc('\n', out);
                }
            }
        }
    }
    return 1;
}

static void extract_templates_from_text(const char *title, const char *text, size_t length,
                                        const char *filter_template, FILE *out, TemplateStats *stats,
                                        OccurrenceTracker *tracker, CompactData *compact) {
    size_t i = 0;
    while (i + 1 < length) {
        if (text[i] == '{' && text[i + 1] == '{') {
            if (i + 2 < length && text[i + 2] == '{') {
                i++;
                continue;
            }
            ParseContext ctx = { text, length, i + 2 };
            size_t end = find_template_end(&ctx, i + 2);
            process_template(title, text, i, end, filter_template, out, stats, tracker, compact);
            i = end;
        } else {
            i++;
        }
    }
}

static void process_dump(const char *dump_path, const char *output_path, const char *filter_template,
                         int list_mode, int compact_mode, const NamespaceFilter *ns_filter) {
    FILE *dump = fopen(dump_path, "r");
    if (!dump) {
        fprintf(stderr, "Failed to open dump file: %s\n", dump_path);
        exit(EXIT_FAILURE);
    }

    CompactData compact;
    CompactData *compact_ptr = NULL;
    if (compact_mode) {
        if (!filter_template) {
            fprintf(stderr, "Error: -compact requires -template\n");
            fclose(dump);
            exit(EXIT_FAILURE);
        }
        compact_init(&compact);
        compact_ptr = &compact;
    }

    FILE *out = NULL;
    int close_out = 0;
    if (!compact_mode) {
        out = stdout;
        if (output_path) {
            out = fopen(output_path, "w");
            if (!out) {
                fprintf(stderr, "Failed to create output file: %s\n", output_path);
                fclose(dump);
                exit(EXIT_FAILURE);
            }
            close_out = 1;
        }
    }

    TemplateStats stats;
    TemplateStats *stats_ptr = NULL;
    if (list_mode) {
        stats_init(&stats);
        stats_ptr = &stats;
    } else if (!compact_mode) {
        fprintf(out, "# article\ttemplate\toccurrence\tparameter\tvalue\n");
    }

    TextBuffer text_buffer;
    text_buffer_init(&text_buffer);

    OccurrenceTracker tracker;
    occurrence_tracker_init(&tracker);

    char *line = NULL;
    size_t cap = 0;
    int inside_page = 0;
    int inside_text = 0;
    int current_ns = -1;
    char current_title[PAGE_TITLE_MAX];
    current_title[0] = '\0';
    size_t page_count = 0;

    while (read_line_dynamic(dump, &line, &cap)) {
        trim_newline(line);

        if (!inside_page) {
            if (strstr(line, "<page>")) {
                inside_page = 1;
                inside_text = 0;
                current_ns = -1;
                current_title[0] = '\0';
                text_buffer_reset(&text_buffer);
            }
            continue;
        }

        if (!inside_text) {
            if (strstr(line, "<title>")) {
                char buf[PAGE_TITLE_MAX];
                extract_text_between(line, "<title>", "</title>", buf, sizeof(buf));
                if (buf[0]) {
                    strncpy(current_title, buf, PAGE_TITLE_MAX - 1);
                    current_title[PAGE_TITLE_MAX - 1] = '\0';
                }
            }

            if (strstr(line, "<ns>")) {
                char buf[32];
                extract_text_between(line, "<ns>", "</ns>", buf, sizeof(buf));
                current_ns = atoi(buf);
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
                    text_buffer_append(&text_buffer, start, (size_t)(close - start));
                    inside_text = 0;
                } else {
                    text_buffer_append(&text_buffer, start, strlen(start));
                    text_buffer_append(&text_buffer, "\n", 1);
                    inside_text = 1;
                }
            }
        } else {
            char *close = strstr(line, "</text>");
            if (close) {
                text_buffer_append(&text_buffer, line, (size_t)(close - line));
                inside_text = 0;
            } else {
                text_buffer_append(&text_buffer, line, strlen(line));
                text_buffer_append(&text_buffer, "\n", 1);
            }
        }

        if (strstr(line, "</page>")) {
            if (ns_filter_accepts(ns_filter, current_ns) && text_buffer.length > 0) {
                text_buffer_terminate(&text_buffer);
                occurrence_tracker_reset(&tracker);
                extract_templates_from_text(current_title, text_buffer.data, text_buffer.length,
                                            filter_template, out, stats_ptr, &tracker, compact_ptr);
            }

            page_count++;
            if (page_count % 100000 == 0) {
                fprintf(stderr, "Processed %zu pages...\n", page_count);
            }

            text_buffer_reset(&text_buffer);
            inside_page = 0;
            inside_text = 0;
            current_ns = -1;
            current_title[0] = '\0';
        }
    }

    if (list_mode) {
        qsort(stats_ptr->items, stats_ptr->size, sizeof(TemplateCount), compare_counts_desc);
        fprintf(out, "# template\tcount\n");
        for (size_t i = 0; i < stats_ptr->size; ++i) {
            fprintf(out, "%s\t%zu\n", stats_ptr->items[i].name, stats_ptr->items[i].count);
        }
        stats_free(stats_ptr);
    }

    if (compact_mode) {
        out = stdout;
        if (output_path) {
            out = fopen(output_path, "w");
            if (!out) {
                fprintf(stderr, "Failed to create output file: %s\n", output_path);
                compact_free(&compact);
                fclose(dump);
                exit(EXIT_FAILURE);
            }
            close_out = 1;
        }

        fprintf(out, "# article\toccurrence");
        for (int i = 0; i < compact.param_count; ++i) {
            fputc('\t', out);
            write_escaped(out, compact.param_names[i]);
        }
        fputc('\n', out);

        for (size_t r = 0; r < compact.row_count; ++r) {
            CompactRow *row = &compact.rows[r];
            write_escaped(out, row->article);
            fprintf(out, "\t%d", row->occurrence);
            for (int i = 0; i < compact.param_count; ++i) {
                fputc('\t', out);
                if (row->values[i]) {
                    write_escaped(out, row->values[i]);
                }
            }
            fputc('\n', out);
        }

        compact_free(&compact);
    }

    fprintf(stderr, "Done. Processed %zu pages total.\n", page_count);

    free(line);
    text_buffer_free(&text_buffer);
    occurrence_tracker_free(&tracker);

    if (close_out && out && out != stdout) {
        fclose(out);
    }
    fclose(dump);
}

static void print_usage_template(const char *prog) {
    fprintf(stderr, "Usage:\n");
    fprintf(stderr, "  %s -templateextract [options] <dump.xml>\n\n", prog);
    fprintf(stderr, "Options:\n");
    fprintf(stderr, "  -template <name>   Extract only templates matching <name>\n");
    fprintf(stderr, "  -compact           One row per template occurrence (requires -template)\n");
    fprintf(stderr, "  -list              List all template names with usage counts\n");
    fprintf(stderr, "  -ns <spec>         Namespace filter (default: 0 only)\n");
    fprintf(stderr, "                       all     - process all namespaces\n");
    fprintf(stderr, "                       0,10,14 - process listed namespaces\n");
    fprintf(stderr, "                     Common: 0=article, 1=talk, 2=user, 4=Wikipedia,\n");
    fprintf(stderr, "                             6=file, 10=template, 14=category\n");
    fprintf(stderr, "  -o <file>          Output file (default: stdout)\n\n");
    fprintf(stderr, "Output format (TSV):\n");
    fprintf(stderr, "  Normal:  article \\t template \\t occurrence \\t parameter \\t value\n");
    fprintf(stderr, "  Compact: article \\t occurrence \\t param1 \\t param2 \\t ...\n");
}

int run_template_extractor(const char *prog, int argc, char **argv) {
    if (argc < 1) {
        print_usage_template(prog);
        return EXIT_FAILURE;
    }

    const char *filter_template = NULL;
    const char *output_path = NULL;
    int list_mode = 0;
    int compact_mode = 0;
    NamespaceFilter ns_filter;
    ns_filter_init_default(&ns_filter);

    int arg_index = 0;
    while (arg_index < argc && argv[arg_index][0] == '-') {
        if (strcmp(argv[arg_index], "-template") == 0) {
            if (arg_index + 1 >= argc) {
                fprintf(stderr, "Error: -template requires an argument\n");
                print_usage_template(prog);
                return EXIT_FAILURE;
            }
            filter_template = argv[arg_index + 1];
            arg_index += 2;
        } else if (strcmp(argv[arg_index], "-compact") == 0) {
            compact_mode = 1;
            arg_index++;
        } else if (strcmp(argv[arg_index], "-list") == 0) {
            list_mode = 1;
            arg_index++;
        } else if (strcmp(argv[arg_index], "-o") == 0) {
            if (arg_index + 1 >= argc) {
                fprintf(stderr, "Error: -o requires a filename\n");
                print_usage_template(prog);
                return EXIT_FAILURE;
            }
            output_path = argv[arg_index + 1];
            arg_index += 2;
        } else if (strcmp(argv[arg_index], "-ns") == 0) {
            if (arg_index + 1 >= argc) {
                fprintf(stderr, "Error: -ns requires an argument (all or comma-separated list)\n");
                print_usage_template(prog);
                return EXIT_FAILURE;
            }
            if (!ns_filter_parse(&ns_filter, argv[arg_index + 1])) {
                return EXIT_FAILURE;
            }
            arg_index += 2;
        } else if (strcmp(argv[arg_index], "-h") == 0 || strcmp(argv[arg_index], "--help") == 0) {
            print_usage_template(prog);
            return EXIT_SUCCESS;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[arg_index]);
            print_usage_template(prog);
            return EXIT_FAILURE;
        }
    }

    if (arg_index >= argc) {
        fprintf(stderr, "Error: No dump file specified\n");
        print_usage_template(prog);
        return EXIT_FAILURE;
    }

    const char *dump_path = argv[arg_index];
    process_dump(dump_path, output_path, filter_template, list_mode, compact_mode, &ns_filter);
    return EXIT_SUCCESS;
}
