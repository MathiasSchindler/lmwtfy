#include "isbn_parse.h"

#include <ctype.h>
#include <string.h>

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

int preceding_has_isbn_label(const char *text, size_t start) {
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

int is_boundary_char(int c) {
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

int parse_isbn_candidate(const char *text, size_t limit, size_t start, IsbnCandidate *cand) {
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
            if (c1 == 0x80 && (c2 >= 0x90 && c2 <= 0x95)) {
                cand->raw[raw_len++] = '-';
                j += 3;
            } else if (c1 == 0x80 && (c2 == 0x88 || c2 == 0x89 || c2 == 0x8A)) {
                cand->raw[raw_len++] = ' ';
                j += 3;
            } else if (c1 == 0x88 && c2 == 0x92) {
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

int is_valid_isbn10(const char *digits) {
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

int is_valid_isbn13(const char *digits) {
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
