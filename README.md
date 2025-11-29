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

### wikiparser

Converts MediaWiki markup to plain text.

```bash
./wikiparser < input.wiki > output.txt
```

- Reads from stdin, writes to stdout
- Strips templates, references, categories, interwiki links
- Preserves headings, lists, basic formatting
- Handles HTML entities and nested structures

**Source:** `wikiparser.c` (~700 lines)

### wikiscanner

Multi-purpose tool for Wikipedia dump analysis and article retrieval.

```bash
# Parse dump to plain text (creates parsed XML + index)
./wikiscanner -parse dewiki.xml dewiki-parsed.xml

# Retrieve single article
./wikiscanner -get dewiki-parsed.xml parsed.bin "Albert Einstein"

# Extract all ISBNs
./wikiscanner -isbnextract dewiki.xml output.tsv

# Locate ISBN positions (detailed)
./wikiscanner -isbnlocator dewiki.xml > hits.tsv

# Process ISBN whitelist
./wikiscanner -isbnconfig summary minCount whitelist.tsv
```

**Modes:**
- `-parse`: Convert full dump to plain text with binary index
- `-get`: Fast article lookup using index
- `-isbnextract`: Find and validate all ISBN candidates
- `-isbnlocator`: Detailed ISBN position reporting
- `-isbnconfig`: Template statistics processing

**Source:** `wikiscanner.c` (~2200 lines)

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
gcc -O2 -o wikiparser wikiparser.c
gcc -O2 -o wikiscanner wikiscanner.c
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
