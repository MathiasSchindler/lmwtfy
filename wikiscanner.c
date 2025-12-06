#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "isbn_parse.h"
#include "scanner_extract.h"
#include "scanner_index.h"
#include "scanner_locator.h"
#include "scanner_parser.h"
#include "scanner_template.h"
#include "scanner_util.h"
#include "scanner_isbnconfig.h"

typedef int (*command_handler_fn)(const char *prog, int argc, char **argv, int verbose);

typedef struct {
    const char *name;
    const char *usage;
    command_handler_fn handler;
} Command;

static int parse_headings_flag(int *argi, int argc, char **argv) {
    int keep_headings = 0;
    if (*argi < argc && strcmp(argv[*argi], "-headings") == 0) {
        keep_headings = 1;
        (*argi)++;
    }
    return keep_headings;
}

static int cmd_isbnlocator(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    (void)verbose;
    if (argc != 1) {
        return EXIT_FAILURE;
    }
    run_isbn_locator(argv[0], NULL);
    return EXIT_SUCCESS;
}

static int cmd_parse(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    int argi = 0;
    int keep_headings = parse_headings_flag(&argi, argc, argv);
    if (argc - argi != 2) {
        return EXIT_FAILURE;
    }
    run_parse_dump(argv[argi], argv[argi + 1], verbose, keep_headings);
    return EXIT_SUCCESS;
}

static int cmd_parsetext(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    int argi = 0;
    int keep_headings = parse_headings_flag(&argi, argc, argv);
    int remaining = argc - argi;
    if (remaining == 0) {
        run_parse_stream(stdin, stdout, verbose, keep_headings);
        return EXIT_SUCCESS;
    }
    if (remaining == 1) {
        FILE *in = fopen(argv[argi], "r");
        if (!in) {
            fprintf(stderr, "Failed to open %s\n", argv[argi]);
            return EXIT_FAILURE;
        }
        run_parse_stream(in, stdout, verbose, keep_headings);
        fclose(in);
        return EXIT_SUCCESS;
    }
    return EXIT_FAILURE;
}

static int cmd_templateextract(const char *prog, int argc, char **argv, int verbose) {
    (void)verbose;
    return run_template_extractor(prog, argc, argv);
}

static int cmd_isbnconfig(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    (void)verbose;
    if (argc != 3) {
        return EXIT_FAILURE;
    }
    size_t min_count = 0;
    if (!parse_size(argv[1], &min_count)) {
        fprintf(stderr, "Invalid minimum count: %s\n", argv[1]);
        return EXIT_FAILURE;
    }
    run_isbn_config(argv[0], min_count, argv[2]);
    return EXIT_SUCCESS;
}

static int cmd_isbnextract(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    (void)verbose;
    if (argc == 1 || argc == 2) {
        const char *dump_path = argv[0];
        const char *output_path = (argc == 2) ? argv[1] : NULL;
        run_isbn_extract_auto(dump_path, output_path);
        return EXIT_SUCCESS;
    }
    if (argc == 3) {
        run_isbn_extract_with_hits(argv[0], argv[1], NULL, argv[2]);
        return EXIT_SUCCESS;
    }
    return EXIT_FAILURE;
}

static int cmd_index(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    (void)verbose;
    if (argc != 2) {
        return EXIT_FAILURE;
    }
    run_indexer(argv[0], argv[1]);
    return EXIT_SUCCESS;
}

static int cmd_get(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    (void)verbose;
    if (argc != 3) {
        return EXIT_FAILURE;
    }
    run_get(argv[0], argv[1], argv[2]);
    return EXIT_SUCCESS;
}

static int cmd_search(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    (void)verbose;
    if (argc != 2) {
        return EXIT_FAILURE;
    }
    run_search(argv[0], argv[1]);
    return EXIT_SUCCESS;
}

static int cmd_toc(const char *prog, int argc, char **argv, int verbose) {
    (void)prog;
    int check = 0;
    int tree = 0;
    int argi = 0;
    while (argi < argc && argv[argi][0] == '-') {
        if (strcmp(argv[argi], "-tree") == 0) {
            tree = 1;
        } else if (strcmp(argv[argi], "-check") == 0) {
            check = 1;
        } else {
            break;
        }
        argi++;
    }
    if (argc - argi != 1) {
        return EXIT_FAILURE;
    }
    run_toc_dump(argv[argi], check, tree, verbose);
    return EXIT_SUCCESS;
}

static const Command commands[] = {
    {"-isbnlocator", "-isbnlocator <dump.xml>", cmd_isbnlocator},
    {"-isbnconfig", "-isbnconfig <summary.tsv> <min-count> <output.tsv>", cmd_isbnconfig},
    {"-isbnextract", "-isbnextract <dump.xml> [<hits.tsv> [<output.tsv>]]", cmd_isbnextract},
    {"-index", "-index <dump.xml> <index.bin>", cmd_index},
    {"-get", "-get <dump.xml> <index.bin> <title>", cmd_get},
    {"-search", "-search <dump.xml> <query>", cmd_search},
    {"-templateextract", "-templateextract [options] <dump.xml>", cmd_templateextract},
    {"-parse", "-parse [-headings] <dump.xml> <parsed.xml>", cmd_parse},
    {"-parsetext", "-parsetext [-headings] [<input.wiki>]", cmd_parsetext},
    {"-toc", "-toc [-tree] [-check] <dump.xml>", cmd_toc},
};

static void print_command_usage(const char *prog, const Command *cmd) {
    fprintf(stderr, "Usage:\n  %s [-v] %s\n", prog, cmd->usage);
    if (strcmp(cmd->name, "-parsetext") == 0) {
        fprintf(stderr, "    stdin->stdout if input.wiki is omitted\n");
    }
}

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage:\n");
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        fprintf(stderr, "  %s [-v] %s\n", prog, commands[i].usage);
    }
    fprintf(stderr, "    stdin->stdout if input.wiki is omitted for -parsetext\n");
}

int main(int argc, char **argv) {
    int argi = 1;
    int verbose = 0;
    while (argi < argc && strcmp(argv[argi], "-v") == 0) {
        verbose = 1;
        argi++;
    }

    if (argi >= argc) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    const char *cmd_name = argv[argi];
    argi++;
    int cmd_argc = argc - argi;
    char **cmd_argv = argv + argi;

    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        if (strcmp(cmd_name, commands[i].name) == 0) {
            int rc = commands[i].handler(argv[0], cmd_argc, cmd_argv, verbose);
            if (rc == EXIT_FAILURE) {
                print_command_usage(argv[0], &commands[i]);
            }
            return rc;
        }
    }

    print_usage(argv[0]);
    return EXIT_FAILURE;
}
