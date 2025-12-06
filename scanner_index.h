#ifndef SCANNER_INDEX_H
#define SCANNER_INDEX_H

void run_indexer(const char *dump_path, const char *index_path);
void run_get(const char *dump_path, const char *index_path, const char *initial_title);
void run_search(const char *dump_path, const char *query);

#endif
