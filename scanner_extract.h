#ifndef SCANNER_EXTRACT_H
#define SCANNER_EXTRACT_H

#include <stdio.h>

void run_isbn_extract_auto(const char *dump_path, const char *output_path);
void run_isbn_extract_with_hits(const char *dump_path, const char *hits_path, FILE *hits_fp, const char *output_path);

#endif
