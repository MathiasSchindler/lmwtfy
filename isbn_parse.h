#ifndef ISBN_PARSE_H
#define ISBN_PARSE_H

#include <stddef.h>

typedef struct {
    char raw[128];
    char normalized[20];
    size_t norm_len;
    size_t end_index;
} IsbnCandidate;

int parse_isbn_candidate(const char *text, size_t limit, size_t start, IsbnCandidate *cand);
int is_valid_isbn10(const char *digits);
int is_valid_isbn13(const char *digits);
int preceding_has_isbn_label(const char *text, size_t start);
int is_boundary_char(int c);

#endif
