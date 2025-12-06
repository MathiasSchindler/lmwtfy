#include "scanner_parser.h"

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>

#include "scanner_util.h"

/* getline prototype for strict C builds */
ssize_t getline(char **lineptr, size_t *n, FILE *stream);

#define STACK_SIZE 1024

typedef struct {
    FILE *fp;
    const char *str_data;
    size_t str_len;
    size_t str_pos;
    int buffer[64];
    int buf_pos;
    int is_string;
} InputSource;

/* Forward declarations for heading support */
static int parse_heading_line(const char *line, size_t len, int *level, char *text_out, size_t out_cap, size_t *leading_out, size_t *trailing_out);
static char *rewrite_headings(const char *text);

static void unget_char(InputSource *src, int c) {
    if (src->buf_pos < (int)(sizeof(src->buffer) / sizeof(src->buffer[0]))) {
        src->buffer[src->buf_pos++] = c;
    }
}

static int get_raw_char(InputSource *src) {
    if (src->buf_pos > 0) {
        return src->buffer[--src->buf_pos];
    }
    if (src->is_string) {
        if (src->str_pos < src->str_len) {
            return (unsigned char)src->str_data[src->str_pos++];
        }
        return EOF;
    }
    return fgetc(src->fp);
}

static int get_char(InputSource *src) {
    int c = get_raw_char(src);
    if (c == '&') {
        char ent[32];
        int i = 0;
        ent[i++] = c;
        int next;
        while (i < 31) {
            next = get_raw_char(src);
            if (next == EOF) break;
            ent[i++] = next;
            if (next == ';') break;
            if (!isalnum(next) && next != '#') {
                break;
            }
        }
        ent[i] = '\0';

        if (ent[i - 1] == ';') {
            if (strcmp(ent, "&lt;") == 0) return '<';
            if (strcmp(ent, "&gt;") == 0) return '>';
            if (strcmp(ent, "&amp;") == 0) return '&';
            if (strcmp(ent, "&quot;") == 0) return '"';
            if (strcmp(ent, "&apos;") == 0) return '\'';
            if (strcmp(ent, "&nbsp;") == 0) return ' ';
            if (strcmp(ent, "&#160;") == 0) return ' ';
        }

        for (int k = i - 1; k >= 1; k--) {
            unget_char(src, ent[k]);
        }
        return '&';
    }
    return c;
}

typedef enum {
    BLOCK_NONE,
    BLOCK_TEMPLATE,
    BLOCK_TABLE,
    BLOCK_COMMENT,
    BLOCK_TAG,
    BLOCK_LINK_IGNORE
} BlockType;

typedef struct {
    BlockType items[STACK_SIZE];
    int sp;
} BlockStack;

static void block_stack_init(BlockStack *s) {
    s->sp = 0;
}

static void block_stack_push(BlockStack *s, BlockType t) {
    if (s->sp < STACK_SIZE) {
        s->items[s->sp++] = t;
    }
}

static void block_stack_pop(BlockStack *s, BlockType expected, int *ignore_level) {
    if (s->sp > 0 && s->items[s->sp - 1] == expected) {
        s->sp--;
        if (*ignore_level > 0) {
            (*ignore_level)--;
        }
    }
}

static BlockType block_stack_top(const BlockStack *s) {
    return (s->sp > 0) ? s->items[s->sp - 1] : BLOCK_NONE;
}

static int is_letter(int c) {
    return isalpha((unsigned char)c);
}

static void emit_char(int c, FILE *out, int *last_was_space) {
    if (c == '\n') {
        fputc('\n', out);
        *last_was_space = 0;
    } else if (isspace(c)) {
        if (!*last_was_space) {
            fputc(' ', out);
            *last_was_space = 1;
        }
    } else {
        fputc(c, out);
        *last_was_space = 0;
    }
}

static void emit_str(const char *s, FILE *out, int *last_was_space) {
    while (*s) {
        emit_char(*s++, out, last_was_space);
    }
}

static void parse_mediawiki(InputSource *src, FILE *out, int keep_headings) {
    int last_was_space = 0;
    int ignore_level = 0;
    BlockStack stack;
    block_stack_init(&stack);
    int prev_c = 0;
    int heading_line = 0;
    int c;

    while ((c = get_char(src)) != EOF) {
        if (c == '\n') {
            if (keep_headings && heading_line) {
                emit_char('\n', out, &last_was_space);
                heading_line = 0;
                prev_c = '\n';
                continue;
            }
            if (ignore_level == 0) {
                int next = get_char(src);
                if (next == '\n') {
                    emit_char('\n', out, &last_was_space);
                    emit_char('\n', out, &last_was_space);
                    while ((next = get_char(src)) == '\n') {
                    }
                    unget_char(src, next);
                } else if (next == '*' || next == '#' || next == ':' || next == ';' || next == '=' || next == '|') {
                    emit_char('\n', out, &last_was_space);
                    unget_char(src, next);
                } else if (next == EOF) {
                    break;
                } else {
                    if (next == '{') {
                        int next2 = get_char(src);
                        if (next2 == '|') {
                            emit_char('\n', out, &last_was_space);
                            unget_char(src, next2);
                            unget_char(src, next);
                        } else {
                            unget_char(src, next2);
                            emit_char(' ', out, &last_was_space);
                            unget_char(src, next);
                        }
                    } else {
                        emit_char(' ', out, &last_was_space);
                        unget_char(src, next);
                    }
                }
            }
            prev_c = '\n';
            heading_line = 0;
            continue;
        }

        if (c == '<') {
            int c2 = get_char(src);
            if (c2 == '!') {
                int c3 = get_char(src);
                if (c3 == '-') {
                    int c4 = get_char(src);
                    if (c4 == '-') {
                        block_stack_push(&stack, BLOCK_COMMENT);
                        ignore_level++;
                        continue;
                    } else {
                        unget_char(src, c4);
                        unget_char(src, c3);
                        unget_char(src, c2);
                    }
                } else {
                    unget_char(src, c3);
                    unget_char(src, c2);
                }
            } else {
                unget_char(src, c2);
            }
        }

        if (ignore_level > 0 && block_stack_top(&stack) == BLOCK_COMMENT) {
            if (c == '-') {
                int c2 = get_char(src);
                if (c2 == '-') {
                    int c3 = get_char(src);
                    if (c3 == '>') {
                        block_stack_pop(&stack, BLOCK_COMMENT, &ignore_level);
                    } else {
                        unget_char(src, c3);
                        unget_char(src, c2);
                    }
                } else {
                    unget_char(src, c2);
                }
            }
            continue;
        }

        if (c == '{') {
            int c2 = get_char(src);
            if (c2 == '{') {
                int c3 = get_char(src);
                if (c3 == '{') {
                    unget_char(src, c3);
                } else {
                    unget_char(src, c3);
                }
                block_stack_push(&stack, BLOCK_TEMPLATE);
                ignore_level++;
                continue;
            } else if (c2 == '|') {
                block_stack_push(&stack, BLOCK_TABLE);
                ignore_level++;
                continue;
            } else {
                unget_char(src, c2);
            }
        }

        if (c == '}') {
            int c2 = get_char(src);
            if (c2 == '}') {
                if (block_stack_top(&stack) == BLOCK_TEMPLATE) {
                    block_stack_pop(&stack, BLOCK_TEMPLATE, &ignore_level);
                    continue;
                }
            } else {
                unget_char(src, c2);
            }
        }
        if (c == '|') {
            int c2 = get_char(src);
            if (c2 == '}') {
                if (block_stack_top(&stack) == BLOCK_TABLE) {
                    block_stack_pop(&stack, BLOCK_TABLE, &ignore_level);
                    continue;
                }
            } else {
                unget_char(src, c2);
            }
        }

        if (ignore_level > 0 && block_stack_top(&stack) != BLOCK_LINK_IGNORE) {
            if (block_stack_top(&stack) == BLOCK_TAG) {
                if (c == '<') {
                    int c2 = get_char(src);
                    if (c2 == '/') {
                        while ((c = get_char(src)) != EOF && c != '>') {
                        }
                        block_stack_pop(&stack, BLOCK_TAG, &ignore_level);
                    } else {
                        unget_char(src, c2);
                    }
                }
            }
            continue;
        }

        if (c == '<') {
            char tag_name[32] = {0};
            int i = 0;
            int is_closing = 0;
            int c2 = get_char(src);
            if (c2 == '/') {
                is_closing = 1;
                c2 = get_char(src);
            }

            while (isalnum(c2) && i < 31) {
                tag_name[i++] = (char)tolower(c2);
                c2 = get_char(src);
            }
            int self_closing = 0;
            while (c2 != EOF && c2 != '>') {
                if (c2 == '/') {
                    self_closing = 1;
                } else {
                    self_closing = 0;
                }
                c2 = get_char(src);
            }

            if (i == 0 || !isalpha((unsigned char)tag_name[0])) {
                emit_char('<', out, &last_was_space);
                if (is_closing) emit_char('/', out, &last_was_space);
                for (int k = 0; k < i; k++) emit_char(tag_name[k], out, &last_was_space);
                continue;
            }

            if (strcmp(tag_name, "ref") == 0 ||
                strcmp(tag_name, "gallery") == 0 ||
                strcmp(tag_name, "math") == 0 ||
                strcmp(tag_name, "style") == 0 ||
                strcmp(tag_name, "script") == 0 ||
                strcmp(tag_name, "references") == 0) {

                if (!is_closing && !self_closing) {
                    block_stack_push(&stack, BLOCK_TAG);
                    ignore_level++;
                }
                continue;
            } else if (strcmp(tag_name, "nowiki") == 0) {
                continue;
            } else if (strcmp(tag_name, "br") == 0) {
                emit_char('\n', out, &last_was_space);
                continue;
            } else {
                continue;
            }
        }

        if (c == '[') {
            int c2 = get_char(src);
            if (c2 == '[') {
                char link_content[4096];
                int len = 0;
                int pipe_pos = -1;
                int nested_links = 0;

                while (1) {
                    int lc = get_char(src);
                    if (lc == EOF) break;

                    if (lc == '[') {
                        int lc2 = get_char(src);
                        if (lc2 == '[') {
                            nested_links++;
                            if (len < 4095) link_content[len++] = '[';
                            if (len < 4095) link_content[len++] = '[';
                            continue;
                        } else {
                            unget_char(src, lc2);
                        }
                    }

                    if (lc == ']') {
                        int lc2 = get_char(src);
                        if (lc2 == ']') {
                            if (nested_links > 0) {
                                nested_links--;
                                if (len < 4095) link_content[len++] = ']';
                                if (len < 4095) link_content[len++] = ']';
                                continue;
                            } else {
                                break;
                            }
                        }
                        unget_char(src, lc2);
                    }
                    if (lc == '|' && nested_links == 0) {
                        if (pipe_pos == -1) pipe_pos = len;
                    }
                    if (len < 4095) link_content[len++] = lc;
                }
                link_content[len] = '\0';

                if (strncasecmp(link_content, "Kategorie:", 10) == 0 ||
                    strncasecmp(link_content, "Category:", 9) == 0 ||
                    strncasecmp(link_content, "Datei:", 6) == 0 ||
                    strncasecmp(link_content, "File:", 5) == 0 ||
                    strncasecmp(link_content, "Image:", 6) == 0 ||
                    strncasecmp(link_content, "Bild:", 5) == 0) {
                    continue;
                }

                if (pipe_pos != -1) {
                    emit_str(link_content + pipe_pos + 1, out, &last_was_space);
                } else {
                    emit_str(link_content, out, &last_was_space);
                }

                int next;
                while ((next = get_char(src)) != EOF) {
                    if (is_letter(next)) {
                        emit_char(next, out, &last_was_space);
                    } else {
                        unget_char(src, next);
                        break;
                    }
                }
                continue;
            } else {
                char ext_buf[4096];
                int len = 0;
                ext_buf[len++] = c2;

                while (1) {
                    int lc = get_char(src);
                    if (lc == EOF) break;
                    if (lc == ']') break;
                    if (len < 4095) ext_buf[len++] = lc;
                }
                ext_buf[len] = '\0';

                char *space = strchr(ext_buf, ' ');
                if (space) {
                    emit_str(space + 1, out, &last_was_space);
                }
                continue;
            }
        }

        if (c == '\'') {
            int c2 = get_char(src);
            if (c2 == '\'') {
                int c3 = get_char(src);
                if (c3 == '\'') {
                    continue;
                } else {
                    unget_char(src, c3);
                    continue;
                }
            } else {
                unget_char(src, c2);
                emit_char(c, out, &last_was_space);
                continue;
            }
        }

        if (c == '=') {
             int c2 = get_char(src);
             if (c2 == '=') {
                 while ((c2 = get_char(src)) == '=') {
                 }
                 unget_char(src, c2);
                 continue;
             } else {
                 unget_char(src, c2);
                 emit_char(c, out, &last_was_space);
                 continue;
             }
        }

        if ((c == '*' || c == '#' || c == ':' || c == ';') && (prev_c == '\n' || prev_c == 0)) {
            if (keep_headings && c == '#') {
                int peek = get_char(src);
                unget_char(src, peek);
                if (peek == '#') {
                    /* Preserve heading markers when keep_headings is set */
                    emit_char(c, out, &last_was_space);
                    heading_line = 1;
                    prev_c = c;
                    continue;
                }
            }

            int next;
            while (1) {
                next = get_char(src);
                if (next != '*' && next != '#' && next != ':' && next != ';') {
                    unget_char(src, next);
                    break;
                }
            }
            continue;
        }

        emit_char(c, out, &last_was_space);
        prev_c = c;
    }
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StringBuffer;

static void sb_init(StringBuffer *sb) {
    sb->cap = 4096;
    sb->data = malloc(sb->cap);
    if (!sb->data) {
        fprintf(stderr, "Out of memory while allocating buffer\n");
        exit(EXIT_FAILURE);
    }
    sb->len = 0;
    sb->data[0] = '\0';
}

static void sb_append(StringBuffer *sb, const char *str) {
    size_t l = strlen(str);
    while (sb->len + l + 1 > sb->cap) {
        sb->cap *= 2;
        char *tmp = realloc(sb->data, sb->cap);
        if (!tmp) {
            fprintf(stderr, "Out of memory while growing buffer\n");
            exit(EXIT_FAILURE);
        }
        sb->data = tmp;
    }
    memcpy(sb->data + sb->len, str, l + 1);
    sb->len += l;
}

static void sb_append_len(StringBuffer *sb, const char *data, size_t len) {
    while (sb->len + len + 1 > sb->cap) {
        sb->cap *= 2;
        char *tmp = realloc(sb->data, sb->cap);
        if (!tmp) {
            fprintf(stderr, "Out of memory while growing buffer\n");
            exit(EXIT_FAILURE);
        }
        sb->data = tmp;
    }
    memcpy(sb->data + sb->len, data, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
}

static void sb_reset(StringBuffer *sb) {
    sb->len = 0;
    sb->data[0] = '\0';
}

void run_parse_dump(const char *input_path, const char *output_path, int verbose, int keep_headings) {
    FILE *in = fopen(input_path, "r");
    if (!in) {
        perror("fopen input");
        exit(EXIT_FAILURE);
    }
    FILE *out = fopen(output_path, "w");
    if (!out) {
        perror("fopen output");
        fclose(in);
        exit(EXIT_FAILURE);
    }

    char *line = NULL;
    size_t cap = 0;
    ssize_t read;

    StringBuffer page_buffer;
    sb_init(&page_buffer);
    StringBuffer text_buffer;
    sb_init(&text_buffer);

    int inside_page = 0;
    int current_ns = -1;
    int skip_page = 0;
    int inside_text = 0;
    int text_processed = 0;
    int logged_page = 0;
    size_t page_counter = 0;
    char current_title[PAGE_TITLE_MAX];
    current_title[0] = '\0';

    while ((read = getline(&line, &cap, in)) != -1) {
        (void)read;
        if (!inside_page) {
            if (strstr(line, "<page>")) {
                inside_page = 1;
                current_ns = -1;
                skip_page = 0;
                inside_text = 0;
                text_processed = 0;
                logged_page = 0;
                current_title[0] = '\0';
                sb_reset(&page_buffer);
                sb_append(&page_buffer, line);
            } else {
                fputs(line, out);
            }
        } else {
            if (!inside_text) {
                char *title_start = strstr(line, "<title>");
                if (title_start) {
                    title_start += 7;
                    char *title_end = strstr(title_start, "</title>");
                    if (title_end) {
                        size_t tlen = (size_t)(title_end - title_start);
                        if (tlen >= sizeof(current_title)) {
                            tlen = sizeof(current_title) - 1;
                        }
                        memcpy(current_title, title_start, tlen);
                        current_title[tlen] = '\0';
                    }
                }
                char *ns_start = strstr(line, "<ns>");
                if (ns_start) {
                    current_ns = atoi(ns_start + 4);
                    if (current_ns != 0) {
                        skip_page = 1;
                    }
                }

                char *text_start = strstr(line, "<text");
                if (text_start) {
                    if (skip_page) {
                        char *text_end = strstr(line, "</text>");
                        if (text_end) {
                            text_processed = 1;
                        } else {
                            inside_text = 1;
                        }
                    } else {
                        if (verbose && !logged_page) {
                            page_counter++;
                            fprintf(stderr, "[parse] #%zu %s\n", page_counter, current_title[0] ? current_title : "(untitled)");
                            logged_page = 1;
                        }
                        fputs(page_buffer.data, out);
                        sb_reset(&page_buffer);

                        char *content_start = strchr(text_start, '>');
                        if (!content_start) {
                            continue;
                        }
                        content_start++;
                        fwrite(line, 1, (size_t)(content_start - line), out);

                        char *text_end = strstr(content_start, "</text>");
                        if (text_end) {
                            *text_end = '\0';
                            char *rewritten = keep_headings ? rewrite_headings(content_start) : NULL;
                            const char *parse_text = rewritten ? rewritten : content_start;

                            InputSource src = {0};
                            src.fp = NULL;
                            src.str_data = parse_text;
                            src.str_len = strlen(parse_text);
                            src.str_pos = 0;
                            src.is_string = 1;
                            src.buf_pos = 0;
                            parse_mediawiki(&src, out, keep_headings);
                            fputs("</text>", out);
                            fputs(text_end + 7, out);
                            if (rewritten) {
                                free(rewritten);
                            }
                            text_processed = 1;
                            if (strstr(text_end + 7, "</page>")) {
                                inside_page = 0;
                            }
                        } else {
                            inside_text = 1;
                            sb_reset(&text_buffer);
                            sb_append(&text_buffer, content_start);
                        }
                    }
                } else {
                    if (!skip_page) {
                        if (text_processed) {
                            fputs(line, out);
                        } else {
                            sb_append(&page_buffer, line);
                        }
                    }
                }

                if (strstr(line, "</page>")) {
                    inside_page = 0;
                }
            } else {
                char *text_end = strstr(line, "</text>");
                if (text_end) {
                    if (!skip_page) {
                        *text_end = '\0';
                        sb_append(&text_buffer, line);

                        char *rewritten = keep_headings ? rewrite_headings(text_buffer.data) : NULL;
                        const char *parse_text = rewritten ? rewritten : text_buffer.data;

                        InputSource src = {0};
                        src.fp = NULL;
                        src.str_data = parse_text;
                        src.str_len = strlen(parse_text);
                        src.str_pos = 0;
                        src.is_string = 1;
                        src.buf_pos = 0;
                        parse_mediawiki(&src, out, keep_headings);

                        fputs("</text>", out);
                        fputs(text_end + 7, out);
                        if (rewritten) {
                            free(rewritten);
                        }
                        if (strstr(text_end + 7, "</page>")) {
                            inside_page = 0;
                        }
                    }
                    inside_text = 0;
                    text_processed = 1;
                } else {
                    if (!skip_page) {
                        sb_append(&text_buffer, line);
                    }
                }
            }
        }
    }

    free(line);
    free(page_buffer.data);
    free(text_buffer.data);
    fclose(in);
    fclose(out);
}

void run_parse_stream(FILE *in, FILE *out, int verbose, int keep_headings) {
    (void)verbose;

    if (!keep_headings) {
        InputSource src = {0};
        src.fp = in;
        src.is_string = 0;
        src.buf_pos = 0;
                        parse_mediawiki(&src, out, keep_headings);
        return;
    }

    TextBuffer buf;
    text_buffer_init(&buf);

    char *line = NULL;
    size_t cap = 0;
    while (read_line_dynamic(in, &line, &cap)) {
        text_buffer_append(&buf, line, strlen(line));
    }
    text_buffer_terminate(&buf);

    char *rewritten = rewrite_headings(buf.data);
    const char *parse_text = rewritten ? rewritten : buf.data;

    InputSource src = {0};
    src.fp = NULL;
    src.str_data = parse_text;
    src.str_len = strlen(parse_text);
    src.str_pos = 0;
    src.is_string = 1;
    src.buf_pos = 0;
    parse_mediawiki(&src, out, keep_headings);

    if (rewritten) {
        free(rewritten);
    }
    text_buffer_free(&buf);
    free(line);
}

static void warn_heading_issue(const char *title, size_t line_no, const char *message, const char *snippet) {
    const char *name = (title && title[0]) ? title : "(untitled)";
    if (snippet && snippet[0]) {
        fprintf(stderr, "[toc-check] %s#L%zu: %s | %s\n", name, line_no, message, snippet);
    } else {
        fprintf(stderr, "[toc-check] %s#L%zu: %s\n", name, line_no, message);
    }
}

static int parse_heading_line(const char *line, size_t len, int *level, char *text_out, size_t out_cap, size_t *leading_out, size_t *trailing_out) {
    const char *p = line;
    size_t skipped_ws = 0;
    while (len > 0 && (*p == ' ' || *p == '\t')) {
        p++;
        len--;
        skipped_ws++;
    }
    if (skipped_ws > 0) {
        if (leading_out) *leading_out = 0;
        if (trailing_out) *trailing_out = 0;
        return 0;
    }

    size_t leading = 0;
    while (leading < len && p[leading] == '=') {
        leading++;
    }
    if (leading_out) {
        *leading_out = leading;
    }
    if (leading == 0 || leading == 1) {
        if (trailing_out) {
            *trailing_out = 0;
        }
        return 0;
    }

    const char *after_leading = p + leading;
    const char *trim_end = p + len;
    while (trim_end > after_leading && (trim_end[-1] == '\n' || trim_end[-1] == '\r' || trim_end[-1] == ' ' || trim_end[-1] == '\t')) {
        trim_end--;
    }

    size_t trailing = 0;
    while (trim_end > after_leading && trim_end[-1] == '=') {
        trailing++;
        trim_end--;
    }
    if (trailing_out) {
        *trailing_out = trailing;
    }
    if (trailing == 0) {
        return 0;
    }

    size_t lvl = (leading < trailing) ? leading : trailing;
    if (lvl == 0 || lvl > 6) {
        return 0;
    }

    const char *text_start = after_leading;
    while (text_start < trim_end && (*text_start == ' ' || *text_start == '\t')) {
        text_start++;
    }
    const char *text_end = trim_end;
    while (text_end > text_start && (text_end[-1] == ' ' || text_end[-1] == '\t')) {
        text_end--;
    }

    size_t text_len = (size_t)(text_end - text_start);
    if (text_len == 0) {
        return 0;
    }
    if (text_len >= out_cap) {
        text_len = out_cap - 1;
    }
    memcpy(text_out, text_start, text_len);
    text_out[text_len] = '\0';
    *level = (int)lvl;
    return 1;
}

static char *rewrite_headings(const char *text) {
    if (!text) {
        return NULL;
    }

    StringBuffer sb;
    sb_init(&sb);

    const char *cursor = text;
    while (cursor && *cursor) {
        const char *line_end = strchr(cursor, '\n');
        size_t len = line_end ? (size_t)(line_end - cursor) : strlen(cursor);

        int level = 0;
        char heading[1024];
        size_t leading = 0;
        size_t trailing = 0;
        int is_heading = parse_heading_line(cursor, len, &level, heading, sizeof(heading), &leading, &trailing);

        if (is_heading) {
            char marks[8];
            size_t mark_len = (size_t)level;
            if (mark_len >= sizeof(marks)) {
                mark_len = sizeof(marks) - 1;
            }
            memset(marks, '#', mark_len);
            marks[mark_len] = '\0';
            sb_append(&sb, marks);
            sb_append(&sb, " ");
            sb_append(&sb, heading);
            if (line_end) {
                sb_append(&sb, "\n");
            }
        } else {
            sb_append_len(&sb, cursor, len);
            if (line_end) {
                sb_append(&sb, "\n");
            }
        }

        if (!line_end) {
            break;
        }
        cursor = line_end + 1;
    }

    return sb.data;
}

typedef struct {
    int level;
    char *text;
} TocEntry;

static void free_toc_entries(TocEntry *entries, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(entries[i].text);
    }
}

static int is_last_sibling(const TocEntry *entries, size_t count, size_t idx) {
    int level = entries[idx].level;
    for (size_t j = idx + 1; j < count; j++) {
        if (entries[j].level <= level) {
            return entries[j].level < level;
        }
    }
    return 1;
}

static int lower_eq(char c, char target) {
    return tolower((unsigned char)c) == target;
}

static int starts_with_ci(const char *s, size_t len, const char *pat) {
    size_t i = 0;
    while (pat[i] && i < len) {
        if (!lower_eq(s[i], pat[i])) return 0;
        i++;
    }
    return pat[i] == '\0';
}

static size_t strip_xml_comments_and_math(const char *line, size_t len, int *in_comment, int *in_math, int *in_highlight, char *out, size_t cap) {
    size_t o = 0;
    size_t i = 0;
    while (i < len) {
        if (!*in_highlight && !*in_math && !*in_comment && i + 4 <= len && line[i] == '<' &&
            lower_eq(line[i + 1], 'm') && lower_eq(line[i + 2], 'a') && lower_eq(line[i + 3], 't') && lower_eq(line[i + 4], 'h')) {
            *in_math = 1;
            while (i < len && line[i] != '>') {
                i++;
            }
            if (i < len) i++; /* consume '>' */
            continue;
        }
        if (*in_math) {
            if (i + 5 <= len && line[i] == '<' && line[i + 1] == '/' &&
                lower_eq(line[i + 2], 'm') && lower_eq(line[i + 3], 'a') && lower_eq(line[i + 4], 't') && lower_eq(line[i + 5], 'h')) {
                while (i < len && line[i] != '>') {
                    i++;
                }
                if (i < len) {
                    i++; /* consume '>' */
                }
                *in_math = 0;
                continue;
            }
            i++;
            continue;
        }

        if (!*in_highlight && !*in_comment && i + 15 <= len && line[i] == '<' && starts_with_ci(&line[i + 1], len - i - 1, "syntaxhighlight")) {
            *in_highlight = 1;
            while (i < len && line[i] != '>') {
                i++;
            }
            if (i < len) i++;
            continue;
        }
        if (*in_highlight) {
            if (i + 16 <= len && line[i] == '<' && line[i + 1] == '/' && starts_with_ci(&line[i + 2], len - i - 2, "syntaxhighlight")) {
                while (i < len && line[i] != '>') {
                    i++;
                }
                if (i < len) i++;
                *in_highlight = 0;
                continue;
            }
            i++;
            continue;
        }

        if (!*in_comment &&
            ((i + 4 <= len && line[i] == '<' && line[i + 1] == '!' && line[i + 2] == '-' && line[i + 3] == '-') ||
             (i + 6 <= len && line[i] == '&' && lower_eq(line[i + 1], 'l') && lower_eq(line[i + 2], 't') && line[i + 3] == ';' && line[i + 4] == '!' && line[i + 5] == '-' && line[i + 6] == '-')) ) {
            *in_comment = 1;
            if (line[i] == '<') {
                i += 4;
            } else {
                i += 7;
            }
            continue;
        }
        if (*in_comment) {
            if ((i + 2 < len && line[i] == '-' && line[i + 1] == '-' && line[i + 2] == '>') ||
                (i + 5 < len && line[i] == '-' && line[i + 1] == '-' && line[i + 2] == '&' && lower_eq(line[i + 3], 'g') && lower_eq(line[i + 4], 't') && line[i + 5] == ';')) {
                *in_comment = 0;
                if (line[i + 2] == '>') {
                    i += 3;
                } else {
                    i += 6;
                }
                continue;
            }
            i++;
            continue;
        }
        if (o + 1 < cap) {
            out[o++] = line[i];
        }
        i++;
    }
    if (o < cap) {
        out[o] = '\0';
    } else if (cap > 0) {
        out[cap - 1] = '\0';
    }
    return o;
}

static void emit_toc(const char *title, const char *text, int check, int tree, FILE *out) {
    const char *cursor = text;
    size_t line_no = 1;
    int seen_level2 = 0;
    char heading[1024];
    char cleaned[4096];
    int in_comment = 0;
    int in_math = 0;
    int in_highlight = 0;

    TocEntry *entries = NULL;
    size_t ecap = 0;
    size_t ecnt = 0;

    while (cursor && *cursor) {
        const char *line_end = strchr(cursor, '\n');
        size_t len = line_end ? (size_t)(line_end - cursor) : strlen(cursor);

        size_t clen = strip_xml_comments_and_math(cursor, len, &in_comment, &in_math, &in_highlight, cleaned, sizeof(cleaned));

        char snippet[160];
        size_t sn = (clen < sizeof(snippet) - 1) ? clen : (sizeof(snippet) - 1);
        memcpy(snippet, cleaned, sn);
        snippet[sn] = '\0';

        int level = 0;
        size_t leading = 0;
        size_t trailing = 0;
        int is_heading = parse_heading_line(cleaned, clen, &level, heading, sizeof(heading), &leading, &trailing);

        if (is_heading) {
            if (!tree) {
                fprintf(out, "%s\t%d\t%s\n", (title && title[0]) ? title : "(untitled)", level, heading);
            } else {
                if (ecnt == ecap) {
                    size_t new_cap = ecap ? ecap * 2 : 32;
                    TocEntry *tmp = realloc(entries, new_cap * sizeof(TocEntry));
                    if (!tmp) {
                        fprintf(stderr, "Out of memory while growing TOC entries\n");
                        free_toc_entries(entries, ecnt);
                        free(entries);
                        exit(EXIT_FAILURE);
                    }
                    entries = tmp;
                    ecap = new_cap;
                }
                entries[ecnt].level = level;
                entries[ecnt].text = dup_string(heading);
                if (!entries[ecnt].text) {
                    fprintf(stderr, "Out of memory while duplicating heading\n");
                    free_toc_entries(entries, ecnt);
                    free(entries);
                    exit(EXIT_FAILURE);
                }
                ecnt++;
            }

            if (check && leading != trailing) {
                warn_heading_issue(title, line_no, "unmatched '=' count", snippet);
            }
            if (level == 2) {
                seen_level2 = 1;
            }
            if (check && level >= 3 && !seen_level2) {
                warn_heading_issue(title, line_no, "level >=3 before any level 2 heading", snippet);
            }
        } else if (check && leading >= 2 && trailing == 0) {
            warn_heading_issue(title, line_no, "opening '=' without closing '='", snippet);
        }

        if (!line_end) {
            break;
        }
        cursor = line_end + 1;
        line_no++;
    }

    if (tree && ecnt > 0) {
        fprintf(out, "%s\n", (title && title[0]) ? title : "(untitled)");
        int stack_idx[8];
        size_t stack_len = 0;
        for (size_t i = 0; i < ecnt; i++) {
            int level = entries[i].level;
            while (stack_len >= (size_t)level && stack_len > 0) {
                stack_len--;
            }
            stack_idx[stack_len++] = (int)i;

            int last_here = is_last_sibling(entries, ecnt, i);
            for (int d = 1; d < level; d++) {
                int ancestor_idx = stack_idx[d - 1];
                int ancestor_last = is_last_sibling(entries, ecnt, (size_t)ancestor_idx);
                fputs(ancestor_last ? "   " : "│  ", out);
            }
            fputs(last_here ? "└─ " : "├─ ", out);
            fprintf(out, "%s\n", entries[i].text);
        }
        free_toc_entries(entries, ecnt);
        free(entries);
    }
}

void run_toc_dump(const char *input_path, int check, int tree, int verbose) {
    FILE *in = fopen(input_path, "r");
    if (!in) {
        perror("fopen input");
        exit(EXIT_FAILURE);
    }

    char *line = NULL;
    size_t cap = 0;
    ssize_t read;

    StringBuffer text_buffer;
    sb_init(&text_buffer);

    int inside_page = 0;
    int inside_text = 0;
    int skip_page = 0;
    int current_ns = -1;
    char current_title[PAGE_TITLE_MAX];
    current_title[0] = '\0';
    int logged_page = 0;
    size_t page_counter = 0;

    while ((read = getline(&line, &cap, in)) != -1) {
        (void)read;
        if (!inside_page) {
            if (strstr(line, "<page>")) {
                inside_page = 1;
                inside_text = 0;
                skip_page = 0;
                current_ns = -1;
                logged_page = 0;
                current_title[0] = '\0';
            }
            continue;
        }

        if (!inside_text) {
            char *title_start = strstr(line, "<title>");
            if (title_start) {
                title_start += 7;
                char *title_end = strstr(title_start, "</title>");
                if (title_end) {
                    size_t tlen = (size_t)(title_end - title_start);
                    if (tlen >= sizeof(current_title)) {
                        tlen = sizeof(current_title) - 1;
                    }
                    memcpy(current_title, title_start, tlen);
                    current_title[tlen] = '\0';
                }
            }

            char *ns_start = strstr(line, "<ns>");
            if (ns_start) {
                current_ns = atoi(ns_start + 4);
                if (current_ns != 0) {
                    skip_page = 1;
                }
            }

            char *text_start = strstr(line, "<text");
            if (text_start) {
                char *text_end = NULL;
                if (skip_page) {
                    text_end = strstr(line, "</text>");
                    if (!text_end) {
                        inside_text = 1;
                    }
                } else {
                    if (verbose && !logged_page) {
                        page_counter++;
                        fprintf(stderr, "[toc] #%zu %s\n", page_counter, current_title[0] ? current_title : "(untitled)");
                        logged_page = 1;
                    }
                    char *content_start = strchr(text_start, '>');
                    if (content_start) {
                        content_start++;
                        text_end = strstr(content_start, "</text>");
                        if (text_end) {
                            *text_end = '\0';
                            emit_toc(current_title, content_start, check, tree, stdout);
                            if (strstr(text_end + 7, "</page>")) {
                                inside_page = 0;
                            }
                        } else {
                            inside_text = 1;
                            sb_reset(&text_buffer);
                            sb_append(&text_buffer, content_start);
                        }
                    }
                }
            }

            if (strstr(line, "</page>")) {
                inside_page = 0;
            }
        } else {
            char *text_end = strstr(line, "</text>");
            if (text_end) {
                if (!skip_page) {
                    *text_end = '\0';
                    sb_append(&text_buffer, line);
                    emit_toc(current_title, text_buffer.data, check, tree, stdout);
                    if (strstr(text_end + 7, "</page>")) {
                        inside_page = 0;
                    }
                }
                inside_text = 0;
            } else {
                if (!skip_page) {
                    sb_append(&text_buffer, line);
                }
            }
        }
    }

    free(line);
    free(text_buffer.data);
    fclose(in);
}
