#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64

#include "scanner_index.h"

#include "scanner_util.h"
#include "isbn_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>

static int compare_article_index(const void *a, const void *b) {
    const ArticleIndex *ai = (const ArticleIndex *)a;
    const ArticleIndex *bi = (const ArticleIndex *)b;
    return strncmp(ai->title, bi->title, INDEX_TITLE_LEN);
}

static void normalize_section_label(const char *src, size_t len, char *dst, size_t cap) {
    size_t i = 0;
    while (i < len && (src[i] == ' ' || src[i] == '\t' || src[i] == '_')) {
        i++;
    }

    size_t d = 0;
    for (; i < len && d + 1 < cap; i++) {
        char c = src[i];
        if (c == '_') {
            c = ' ';
        } else if (c == '\t' || c == '\r') {
            c = ' ';
        }
        if (c == ' ' && (d == 0 || dst[d - 1] == ' ')) {
            continue;
        }
        dst[d++] = c;
    }

    while (d > 0 && dst[d - 1] == ' ') {
        d--;
    }
    dst[d] = '\0';
}

static int parse_heading_marker(const char *line, size_t len, int *level_out, const char **title_start_out, size_t *title_len_out) {
    size_t hashes = 0;
    while (hashes < len && line[hashes] == '#') {
        hashes++;
    }
    if (hashes < 2 || hashes > 6) {
        return 0;
    }
    size_t pos = hashes;
    while (pos < len && isspace((unsigned char)line[pos])) {
        pos++;
    }
    if (pos >= len) {
        return 0;
    }

    size_t title_start = pos;
    size_t title_len = len - title_start;
    while (title_len > 0 && isspace((unsigned char)line[title_start + title_len - 1])) {
        title_len--;
    }
    if (title_len == 0) {
        return 0;
    }

    if (level_out) {
        *level_out = (int)hashes;
    }
    if (title_start_out) {
        *title_start_out = line + title_start;
    }
    if (title_len_out) {
        *title_len_out = title_len;
    }
    return 1;
}

static void set_section_fragment(const char *fragment, char *section_fragment, char *normalized_section) {
    if (!fragment) {
        section_fragment[0] = '\0';
        normalized_section[0] = '\0';
        return;
    }
    strncpy(section_fragment, fragment, PAGE_TITLE_MAX - 1);
    section_fragment[PAGE_TITLE_MAX - 1] = '\0';
    normalize_section_label(section_fragment, strlen(section_fragment), normalized_section, PAGE_TITLE_MAX);
}

static int extract_section_slice(const char *text, const char *section_name, char **slice_start, size_t *slice_len) {
    if (!section_name || !section_name[0]) {
        return 0;
    }

    const char *cursor = text;
    size_t target_len = strlen(section_name);

    while (cursor && *cursor) {
        const char *line_end = strchr(cursor, '\n');
        size_t len = line_end ? (size_t)(line_end - cursor) : strlen(cursor);

        int level = 0;
        const char *title_start = NULL;
        size_t title_len = 0;

        if (parse_heading_marker(cursor, len, &level, &title_start, &title_len)) {
            char normalized_line[PAGE_TITLE_MAX];
            normalize_section_label(title_start, title_len, normalized_line, sizeof(normalized_line));
            if (normalized_line[0] && strncasecmp(normalized_line, section_name, target_len) == 0 && strlen(normalized_line) == target_len) {
                const char *section_start = cursor;
                const char *scan = line_end ? line_end + 1 : cursor + len;

                while (scan && *scan) {
                    const char *next_end = strchr(scan, '\n');
                    size_t next_len = next_end ? (size_t)(next_end - scan) : strlen(scan);
                    int next_level = 0;
                    if (parse_heading_marker(scan, next_len, &next_level, NULL, NULL) && next_level <= level) {
                        *slice_start = (char *)section_start;
                        *slice_len = (size_t)(scan - section_start);
                        return 1;
                    }
                    if (!next_end) {
                        break;
                    }
                    scan = next_end + 1;
                }

                *slice_start = (char *)section_start;
                *slice_len = strlen(section_start);
                return 1;
            }
        }

        if (!line_end) {
            break;
        }
        cursor = line_end + 1;
    }
    return 0;
}

void run_indexer(const char *dump_path, const char *index_path) {
    FILE *fp = fopen(dump_path, "r");
    if (!fp) { perror("fopen dump"); exit(1); }
    FILE *idx_fp = fopen(index_path, "wb");
    if (!idx_fp) { perror("fopen index"); exit(1); }

    setvbuf(fp, NULL, _IOFBF, 1 << 20);
    setvbuf(idx_fp, NULL, _IOFBF, 1 << 18);
#ifdef POSIX_FADV_SEQUENTIAL
    posix_fadvise(fileno(fp), 0, 0, POSIX_FADV_SEQUENTIAL);
#endif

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
                snprintf(current_title, INDEX_TITLE_LEN, "%.255s", buf);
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

void run_get(const char *dump_path, const char *index_path, const char *initial_title) {
    char current_title[PAGE_TITLE_MAX];
    char section_fragment[PAGE_TITLE_MAX] = {0};
    char normalized_section[PAGE_TITLE_MAX] = {0};

    const char *hash = strchr(initial_title, '#');
    if (hash) {
        size_t base_len = (size_t)(hash - initial_title);
        if (base_len >= PAGE_TITLE_MAX) {
            base_len = PAGE_TITLE_MAX - 1;
        }
        memcpy(current_title, initial_title, base_len);
        current_title[base_len] = '\0';
        set_section_fragment(hash + 1, section_fragment, normalized_section);
    } else {
        strncpy(current_title, initial_title, PAGE_TITLE_MAX - 1);
        current_title[PAGE_TITLE_MAX - 1] = '\0';
    }

    int redirects_followed = 0;
    const int MAX_REDIRECTS = 5;

    while (redirects_followed < MAX_REDIRECTS) {
        FILE *idx_fp = fopen(index_path, "rb");
        if (!idx_fp) { perror("fopen index"); exit(1); }
        setvbuf(idx_fp, NULL, _IOFBF, 1 << 18);

        fseek(idx_fp, 0, SEEK_END);
        long fileSize = ftell(idx_fp);
        size_t count = fileSize / sizeof(ArticleIndex);

        size_t left = 0;
        size_t right = count;
        int64_t found_offset = -1;
        int64_t found_length = 0;

        ArticleIndex tmp;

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
            setvbuf(dump_fp, NULL, _IOFBF, 1 << 20);
#ifdef POSIX_FADV_RANDOM
            posix_fadvise(fileno(dump_fp), found_offset, found_length, POSIX_FADV_RANDOM);
#endif
            fseeko(dump_fp, found_offset, SEEK_SET);

            char *buf = malloc(found_length + 1);
            if (!buf) { fprintf(stderr, "OOM\n"); exit(1); }
            size_t rd = fread(buf, 1, found_length, dump_fp);
            (void)rd;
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

                        char *redir_hash = strchr(new_title, '#');
                        if (redir_hash) {
                            *redir_hash = '\0';
                            set_section_fragment(redir_hash + 1, section_fragment, normalized_section);
                        }

                        strncpy(current_title, new_title, PAGE_TITLE_MAX - 1);
                        current_title[PAGE_TITLE_MAX - 1] = '\0';

                        free(buf);
                        redirects_followed++;
                        continue;
                    }
                } else {
                    while (*p && isspace((unsigned char)*p)) p++;
                    char *end = p;
                    while (*end && *end != '\n') end++;

                    size_t len = end - p;
                    if (len > 0) {
                         if (len >= PAGE_TITLE_MAX) len = PAGE_TITLE_MAX - 1;
                         char new_title[PAGE_TITLE_MAX];
                         memcpy(new_title, p, len);
                         new_title[len] = '\0';

                         while (len > 0 && isspace((unsigned char)new_title[len-1])) {
                             new_title[--len] = '\0';
                         }

                         char *redir_hash = strchr(new_title, '#');
                         if (redir_hash) {
                             *redir_hash = '\0';
                             set_section_fragment(redir_hash + 1, section_fragment, normalized_section);
                         }

                         strncpy(current_title, new_title, PAGE_TITLE_MAX - 1);
                         current_title[PAGE_TITLE_MAX - 1] = '\0';

                         free(buf);
                         redirects_followed++;
                         continue;
                    }
                }
            }

            if (normalized_section[0]) {
                char *section_start = NULL;
                size_t section_len = 0;
                if (extract_section_slice(actual_text, normalized_section, &section_start, &section_len)) {
                    fwrite(section_start, 1, section_len, stdout);
                    if (section_len == 0 || section_start[section_len - 1] != '\n') {
                        fputc('\n', stdout);
                    }
                } else {
                    fprintf(stderr, "Section '%s' not found; returning full article.\n", section_fragment[0] ? section_fragment : "(unnamed)");
                    printf("%s\n", actual_text);
                }
            } else {
                printf("%s\n", actual_text);
            }
            free(buf);
            return;

        } else {
            fprintf(stderr, "Article '%s' not found.\n", current_title);
            return;
        }
    }
    fprintf(stderr, "Too many redirects.\n");
}

void run_search(const char *dump_path, const char *query) {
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
                snprintf(current_title, PAGE_TITLE_MAX, "%.511s", buf);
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

