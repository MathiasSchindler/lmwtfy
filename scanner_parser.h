#ifndef SCANNER_PARSER_H
#define SCANNER_PARSER_H

#include <stdio.h>

void run_parse_dump(const char *input_path, const char *output_path, int verbose, int keep_headings);
void run_parse_stream(FILE *in, FILE *out, int verbose, int keep_headings);
void run_toc_dump(const char *input_path, int check, int tree, int verbose);

#endif
