#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* 
 * wikiparser.c
 * Converts MediaWiki markup to plain text.
 * Reads from stdin, writes to stdout.
 */

#define BUFFER_SIZE 4096

/* Input buffering with entity decoding */
typedef struct {
    FILE *fp;
    const char *str_data;
    size_t str_len;
    size_t str_pos;
    int buffer[64];
    int buf_pos;
    int is_string;
} InputSource;

void unget_char(InputSource *src, int c) {
    if (src->buf_pos < 64) {
        src->buffer[src->buf_pos++] = c;
    }
}

int get_raw_char(InputSource *src) {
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

int get_char(InputSource *src) {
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
        
        if (ent[i-1] == ';') {
            if (strcmp(ent, "&lt;") == 0) return '<';
            if (strcmp(ent, "&gt;") == 0) return '>';
            if (strcmp(ent, "&amp;") == 0) return '&';
            if (strcmp(ent, "&quot;") == 0) return '"';
            if (strcmp(ent, "&apos;") == 0) return '\'';
            if (strcmp(ent, "&nbsp;") == 0) return ' ';
            if (strcmp(ent, "&#160;") == 0) return ' ';
        }
        
        /* Push back */
        for (int k = i - 1; k >= 1; k--) {
            unget_char(src, ent[k]);
        }
        return '&';
    }
    return c;
}

/* Output buffering for whitespace collapsing */
int last_was_space = 0;

void emit_char(int c, FILE *out) {
    if (c == '\n') {
        fputc('\n', out);
        last_was_space = 0;
    } else if (isspace(c)) {
        /* Treat all non-newline whitespace as space */
        if (!last_was_space) {
            fputc(' ', out);
            last_was_space = 1;
        }
    } else {
        fputc(c, out);
        last_was_space = 0;
    }
}

void emit_str(const char *s, FILE *out) {
    while (*s) emit_char(*s++, out);
}

/* State definitions */
typedef enum {
    STATE_TEXT,
    STATE_TEMPLATE,
    STATE_TABLE,
    STATE_LINK,
    STATE_EXT_LINK,
    STATE_TAG,
    STATE_COMMENT,
    STATE_HEADING
} ParserState;

/* Helper to check if a character is a letter (for trail links) */
int is_letter(int c) {
    return isalpha(c);
}

void parse_mediawiki(InputSource *src, FILE *out) {
    src->buf_pos = 0;
    
    int c;
    
    /* 
     * Strategy:
     * We use a stack-like approach for "ignoring".
     * 0 = processing text
     * >0 = ignoring (inside template, table, etc.)
     */
    int ignore_level = 0;
    
    #define STACK_SIZE 1024
    enum BlockType {
        BLOCK_NONE,
        BLOCK_TEMPLATE, /* {{ ... }} */
        BLOCK_TABLE,    /* {| ... |} */
        BLOCK_COMMENT,  /* <!-- ... --> */
        BLOCK_TAG,      /* <ref> ... </ref> etc */
        BLOCK_LINK_IGNORE /* [[Category:...]] etc */
    } stack[STACK_SIZE];
    int sp = 0; /* stack pointer */

    /* Helper to push/pop */
    void push(enum BlockType type) {
        if (sp < STACK_SIZE) stack[sp++] = type;
        ignore_level++;
    }
    void pop(enum BlockType type) {
        if (sp > 0 && stack[sp-1] == type) {
            sp--;
            ignore_level--;
        }
    }
    enum BlockType top() {
        return (sp > 0) ? stack[sp-1] : BLOCK_NONE;
    }

    int prev_c = 0;
    
    while ((c = get_char(src)) != EOF) {
        
        /* Smart Newline Handling */
        if (c == '\n') {
            /* Only apply smart newline if we are NOT ignoring content */
            if (ignore_level == 0) {
                int next = get_char(src);
                if (next == '\n') {
                    /* Double newline -> Paragraph break */
                    emit_char('\n', out);
                    emit_char('\n', out);
                    /* Consume all subsequent newlines */
                    while ((next = get_char(src)) == '\n');
                    unget_char(src, next);
                } else if (next == '*' || next == '#' || next == ':' || next == ';' || next == '=' || next == '|') {
                    /* List item, Heading, Table -> Keep newline */
                    emit_char('\n', out);
                    unget_char(src, next);
                } else if (next == EOF) {
                    break;
                } else {
                    /* Single newline followed by text -> Space */
                    /* But check if it's a table start {| */
                    if (next == '{') {
                        int next2 = get_char(src);
                        if (next2 == '|') {
                            emit_char('\n', out);
                            unget_char(src, next2);
                            unget_char(src, next);
                        } else {
                            unget_char(src, next2);
                            emit_char(' ', out);
                            unget_char(src, next);
                        }
                    } else {
                        emit_char(' ', out);
                        unget_char(src, next);
                    }
                }
            } else {
                /* If ignoring, just process it (it might be part of the structure) */
                /* But we don't emit anything when ignoring */
            }
            prev_c = '\n';
            continue;
        }

        /* Check for start of structures */
        
        /* 1. Comments <!-- */
        if (c == '<') {
            int c2 = get_char(src);
            if (c2 == '!') {
                int c3 = get_char(src);
                if (c3 == '-') {
                    int c4 = get_char(src);
                    if (c4 == '-') {
                        push(BLOCK_COMMENT);
                        continue;
                    } else { unget_char(src, c4); unget_char(src, c3); unget_char(src, c2); }
                } else { unget_char(src, c3); unget_char(src, c2); }
            } else { unget_char(src, c2); }
        }
        
        /* Handle Comment End */
        if (ignore_level > 0 && top() == BLOCK_COMMENT) {
            if (c == '-') {
                int c2 = get_char(src);
                if (c2 == '-') {
                    int c3 = get_char(src);
                    if (c3 == '>') {
                        pop(BLOCK_COMMENT);
                    } else {
                        unget_char(src, c3);
                        unget_char(src, c2);
                    }
                } else {
                    unget_char(src, c2);
                }
            }
            continue; /* Ignore content inside comment */
        }
        
        /* 2. Templates {{ */
        if (c == '{') {
            int c2 = get_char(src);
            if (c2 == '{') {
                int c3 = get_char(src);
                if (c3 == '{') {
                     unget_char(src, c3);
                } else {
                    unget_char(src, c3);
                }
                push(BLOCK_TEMPLATE);
                continue;
            } else if (c2 == '|') {
                push(BLOCK_TABLE);
                continue;
            } else {
                unget_char(src, c2);
            }
        }
        
        /* Handle Template/Table End */
        if (c == '}') {
            int c2 = get_char(src);
            if (c2 == '}') {
                if (top() == BLOCK_TEMPLATE) {
                    pop(BLOCK_TEMPLATE);
                    continue;
                }
            } else {
                unget_char(src, c2);
            }
        }
        if (c == '|') {
            int c2 = get_char(src);
            if (c2 == '}') {
                if (top() == BLOCK_TABLE) {
                    pop(BLOCK_TABLE);
                    continue;
                }
            } else {
                unget_char(src, c2);
            }
        }
        
        /* If we are ignoring, continue */
        if (ignore_level > 0 && top() != BLOCK_LINK_IGNORE) {
            if (top() == BLOCK_TAG) {
                if (c == '<') {
                    int c2 = get_char(src);
                    if (c2 == '/') {
                         while ((c = get_char(src)) != EOF && c != '>');
                         pop(BLOCK_TAG);
                    } else {
                        unget_char(src, c2);
                    }
                }
            }
            continue;
        }

        /* 3. Tags <... */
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
                tag_name[i++] = tolower(c2);
                c2 = get_char(src);
            }
            int self_closing = 0;
            while (c2 != EOF && c2 != '>') {
                if (c2 == '/') self_closing = 1;
                else self_closing = 0;
                c2 = get_char(src);
            }
            
            if (i == 0 || !isalpha(tag_name[0])) {
                emit_char('<', out);
                if (is_closing) emit_char('/', out);
                for(int k=0; k<i; k++) emit_char(tag_name[k], out);
                continue; 
            }

            if (strcmp(tag_name, "ref") == 0 || 
                strcmp(tag_name, "gallery") == 0 || 
                strcmp(tag_name, "math") == 0 ||
                strcmp(tag_name, "style") == 0 ||
                strcmp(tag_name, "script") == 0 ||
                strcmp(tag_name, "references") == 0) {
                
                if (!is_closing && !self_closing) {
                    push(BLOCK_TAG);
                }
                continue;
            } else if (strcmp(tag_name, "nowiki") == 0) {
                continue;
            } else if (strcmp(tag_name, "br") == 0) {
                emit_char('\n', out);
                continue;
            } else {
                continue;
            }
        }
        
        /* 4. Links [[ ... ]] */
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
                    emit_str(link_content + pipe_pos + 1, out);
                } else {
                    emit_str(link_content, out);
                }
                
                int next;
                while ((next = get_char(src)) != EOF) {
                    if (is_letter(next)) {
                        emit_char(next, out);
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
                    emit_str(space + 1, out);
                }
                continue;
            }
        }
        
        /* 5. Formatting ''' or '' */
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
                emit_char(c, out);
                continue;
            }
        }
        
        /* 6. Headings == */
        if (c == '=') {
             int c2 = get_char(src);
             if (c2 == '=') {
                 while ((c2 = get_char(src)) == '=');
                 unget_char(src, c2);
                 continue;
             } else {
                 unget_char(src, c2);
                 emit_char(c, out);
                 continue;
             }
        }
        
        /* 7. Lists *, #, :, ; */
        if ((c == '*' || c == '#' || c == ':' || c == ';') && (prev_c == '\n' || prev_c == 0)) {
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
        
        emit_char(c, out);
        prev_c = c;
    }
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StringBuffer;

void sb_init(StringBuffer *sb) {
    sb->cap = 4096;
    sb->data = malloc(sb->cap);
    sb->len = 0;
    sb->data[0] = '\0';
}

void sb_append(StringBuffer *sb, const char *str) {
    size_t l = strlen(str);
    while (sb->len + l + 1 > sb->cap) {
        sb->cap *= 2;
        sb->data = realloc(sb->data, sb->cap);
    }
    strcpy(sb->data + sb->len, str);
    sb->len += l;
}

void sb_reset(StringBuffer *sb) {
    sb->len = 0;
    sb->data[0] = '\0';
}

void process_dump(const char *input_path, const char *output_path) {
    FILE *in = fopen(input_path, "r");
    if (!in) { perror("fopen input"); exit(1); }
    FILE *out = fopen(output_path, "w");
    if (!out) { perror("fopen output"); exit(1); }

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
    
    while ((read = getline(&line, &cap, in)) != -1) {
        if (!inside_page) {
            if (strstr(line, "<page>")) {
                inside_page = 1;
                current_ns = -1;
                skip_page = 0;
                inside_text = 0;
                text_processed = 0;
                sb_reset(&page_buffer);
                sb_append(&page_buffer, line);
            } else {
                fputs(line, out);
            }
        } else {
            /* Inside page */
            if (!inside_text) {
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
                        /* Skip until </page> */
                        /* But we need to consume the text block first */
                        char *text_end = strstr(line, "</text>");
                        if (text_end) {
                            /* Single line text, done with text */
                            text_processed = 1;
                        } else {
                            inside_text = 1; /* Mark as inside text to skip subsequent lines */
                        }
                    } else {
                        /* Keep page */
                        fputs(page_buffer.data, out);
                        sb_reset(&page_buffer);
                        
                        char *content_start = strchr(text_start, '>');
                        if (content_start) {
                            content_start++;
                            fwrite(line, 1, content_start - line, out);
                            
                            char *text_end = strstr(content_start, "</text>");
                            if (text_end) {
                                *text_end = '\0';
                                InputSource src;
                                src.fp = NULL;
                                src.str_data = content_start;
                                src.str_len = strlen(content_start);
                                src.str_pos = 0;
                                src.is_string = 1;
                                src.buf_pos = 0;
                                parse_mediawiki(&src, out);
                                fputs("</text>", out);
                                fputs(text_end + 7, out);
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
                    }
                } else {
                    if (skip_page) {
                        /* Do nothing, just waiting for </page> */
                    } else {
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
                /* Inside text block */
                char *text_end = strstr(line, "</text>");
                if (text_end) {
                    if (!skip_page) {
                        *text_end = '\0';
                        sb_append(&text_buffer, line);
                        
                        InputSource src;
                        src.fp = NULL;
                        src.str_data = text_buffer.data;
                        src.str_len = text_buffer.len;
                        src.str_pos = 0;
                        src.is_string = 1;
                        src.buf_pos = 0;
                        parse_mediawiki(&src, out);
                        
                        fputs("</text>", out);
                        
                        /* Write the rest of the line (after </text>) */
                        fputs(text_end + 7, out); 
                        /* Note: text_end + 7 might contain </page> */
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

int main(int argc, char **argv) {
    if (argc == 4 && strcmp(argv[1], "-dump") == 0) {
        process_dump(argv[2], argv[3]);
        return 0;
    }

    FILE *in = stdin;
    if (argc > 1) {
        in = fopen(argv[1], "r");
        if (!in) {
            perror("fopen");
            return 1;
        }
    }
    
    InputSource src;
    src.fp = in;
    src.is_string = 0;
    src.buf_pos = 0;
    
    parse_mediawiki(&src, stdout);
    
    if (in != stdin) fclose(in);
    return 0;
}
