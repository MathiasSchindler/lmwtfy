# Wikipedia Tools

A collection of tools for processing German Wikipedia dumps. All tools were generated with assistance from large language models.

## License

- Human contributions: CC0 (Public Domain)
- LLM-generated code: provided as-is

## Data Files

| File | Description |
|------|-------------|
| `dewiki-*-pages-articles-multistream.xml` | Raw Wikipedia dump (MediaWiki XML export) |
| `dewiki-*-parsed.xml` | Pre-parsed dump with plain-text article content |
| `parsed.bin` / `index.bin` | Binary index files for fast article lookup |
| `full*.tsv` | ISBN extraction results (all candidates) |
| `structure.md` | Documentation of the XML dump format |
| `mediawikisyntax.md` | MediaWiki markup reference |

## Tools

### wikiscanner

Multi-purpose tool for Wikipedia dump analysis and article retrieval.

```bash
# Parse dump to plain text (creates parsed XML + index)
./wikiscanner -parse dewiki.xml dewiki-parsed.xml

# Parse wikitext stream (stdin -> stdout)
./wikiscanner -parsetext < input.wiki > output.txt

# Retrieve single article
./wikiscanner -get dewiki-parsed.xml parsed.bin "Albert Einstein"

# Extract all ISBNs
./wikiscanner -isbnextract dewiki.xml output.tsv

# Locate ISBN positions (detailed)
./wikiscanner -isbnlocator dewiki.xml > hits.tsv

# Process ISBN whitelist
./wikiscanner -isbnconfig summary minCount whitelist.tsv

# Headings-only table of contents
./wikiscanner -toc [-tree] [-check] dewiki.xml > toc.tsv
```

**Global option:**
- `-v` prints progress info to stderr for long-running modes (`-parse`, `-toc`).

**CLI notes:**
- Subcommands share das globale `-v` (muss vor dem Subcommand stehen).
- Bei falschen Parametern zeigt jeder Modus seine eigene Usage-Zeile; die Gesamtliste folgt nur bei unbekannten Subcommands.

**Modes (all in `wikiscanner.c` + `scanner_*.c`):**
- `-parse <dump.xml> <parsed.xml>`: Convert dump to plain text, rewrite `<text>` blocks, keep XML structure; verbose shows article titles while parsing.
- `-parsetext [file]`: Convert raw wikitext stream (stdin if omitted) to plain text.
- `-get <parsed.xml> <index.bin> <title>`: Fast lookup from parsed dump using binary index.
- `-index <parsed.xml> <index.bin>`: Build index file for parsed dump.
- `-search <parsed.xml> <query>`: Simple full-text search over parsed dump.
- `-isbnextract <dump.xml> [output.tsv]`: Extract and validate ISBN candidates; auto-detects ISBN labels, templates, and links.
- `-isbnlocator <dump.xml>`: Detailed ISBN hit positions plus per-template summary.
- `-isbnconfig <summary.tsv> <min-count> <output.tsv>`: Consolidate template summary into whitelist.
- `-templateextract [options] <dump.xml> [output.tsv]`: Extract template parameters (see below).
- `-toc [-tree] [-check] <dump.xml>`: Stream headings (namespace 0) as table-of-contents data. `-tree` pretty-prints with ASCII connectors; `-check` warns on heading issues (mismatched '=' or level ≥3 before any level 2).

**Template extraction (wikiscanner -templateextract)**

### Template extraction (wikiscanner -templateextract)

Extracts template parameters from Wikipedia articles using the `-templateextract` subcommand of `wikiscanner`.

```bash
# Extract all templates (namespace 0 only, default)
./wikiscanner -templateextract dump.xml [output.tsv]

# Extract specific template
./wikiscanner -templateextract -template Personendaten dump.xml [output.tsv]

# List template usage counts
./wikiscanner -templateextract -list dump.xml [output.tsv]

# Process all namespaces
./wikiscanner -templateextract -ns all dump.xml [output.tsv]

# Process specific namespaces (0=article, 10=template, 14=category)
./wikiscanner -templateextract -ns 0,10,14 dump.xml [output.tsv]

# Combine options
./wikiscanner -templateextract -template Infobox -ns 10 dump.xml [output.tsv]
```

**Output format (TSV):**
```
article \t template \t occurrence \t parameter \t value
```

The `occurrence` counter tracks how often a template appears within a single article (1 = first use, 2 = second use, etc.). It resets for each new article and template name.

**Example (Personendaten):**
```
Ang Lee	Personendaten	1	NAME	Lee, Ang
Ang Lee	Personendaten	1	KURZBESCHREIBUNG	taiwanischer Regisseur
Ang Lee	Personendaten	1	GEBURTSDATUM	23. Oktober 1954
```

**Example (multiple occurrences):**
```
Edel-Tanne	Webarchiv	1	url	http://example1.com
Edel-Tanne	Webarchiv	1	text	Link 1
Edel-Tanne	Webarchiv	2	url	http://example2.com
Edel-Tanne	Webarchiv	2	text	Link 2
```

**Notes:**
- Only namespace 0 (main articles) is processed
- Empty parameter values are skipped
- Positional parameters get numeric names (`1`, `2`, etc.)
- Nested templates and links are handled correctly
- Values are escaped: tabs → `\t`, newlines → `\n`, backslash → `\\`

**Source:** `scanner_template.c` (subcommand of wikiscanner)

## Projects

### isbnfalsch/

Dataset of invalid ISBNs found in German Wikipedia. Includes:
- TSV snapshots with checksum failures
- Interactive HTML visualization (Plotly)
- Temporal tracking across dump versions

See [isbnfalsch/README.md](isbnfalsch/README.md)

### lmwtfy/

"Let Me Wikipedia That For You" - Web interface connecting an LLM to local Wikipedia data.

```bash
cd lmwtfy && python3 server.py
# Open http://localhost:8080
```

- Python HTTP server with SSE streaming
- Ollama integration (qwen3:8b default)
- Real-time tool call visualization
- Uses `wikiscanner -get` for article retrieval

See [lmwtfy/](lmwtfy/)

## Building

```bash
make
make test  # einfache Smoke-Tests (CLI, Fehlerpfade)
```

No external dependencies. Tested on Linux with GCC.

## Typical Workflow

```bash
# 1. Download dump
wget https://dumps.wikimedia.org/dewiki/latest/dewiki-latest-pages-articles-multistream.xml.bz2
bunzip2 dewiki-latest-pages-articles-multistream.xml.bz2

# 2. Parse to plain text (creates index)
./wikiscanner -parse dewiki.xml dewiki-parsed.xml

# 3. Query articles
./wikiscanner -get dewiki-parsed.xml parsed.bin "Berlin"

# 4. Extract ISBNs
./wikiscanner -isbnextract dewiki.xml full.tsv
awk -F'\t' '$7=="0"' full.tsv > isbnfalsch.tsv
```
