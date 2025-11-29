# Wikipedia Dump Structure Notes

## Root Layout
- The dump is a single `<mediawiki>` document with attributes like `xmlns`, `xmlns:xsi`, `xsi:schemaLocation`, `version`, and `xml:lang` (e.g., `de`).
- The first child is `<siteinfo>` containing wiki metadata (`sitename`, `dbname`, `base`, `generator`, etc.).
- After `<siteinfo>`, the document is a flat sequence of `<page>` elements, one per article, template, category page, etc.
- Dumps exported with `--current` contain only the latest `<revision>` per page; historical dumps include multiple `<revision>` elements per `<page>`.

```xml
<mediawiki xmlns="http://www.mediawiki.org/xml/export-0.11/" version="0.11" xml:lang="de">
  <siteinfo> ... </siteinfo>
  <page>
    <title>Albert Einstein</title>
    <ns>0</ns>
    <id>1234</id>
    <redirect title="Albert Einstein (Physiker)" />
    <revision>
      <id>987654321</id>
      <timestamp>2025-10-01T12:34:56Z</timestamp>
      <contributor>
        <username>Benutzername</username>
        <id>123456</id>
      </contributor>
      <comment>Bearbeitungskommentar</comment>
      <model>wikitext</model>
      <format>text/x-wiki</format>
      <text xml:space="preserve" bytes="12345">...MediaWiki-Markup...</text>
      <sha1>abc123...</sha1>
    </revision>
  </page>
</mediawiki>
```

## Namespace & Page Metadata
- `<ns>` gives the namespace index. Notable values: `0` main, `1` talk, `2` user, `4` Wikipedia project, `6` file, `10` template, `14` category.
- Redirects are marked with a self-closing `<redirect>` tag; the actual wikitext also starts with `#REDIRECT [[Ziel]]`.
- There is exactly one `<title>`, `<ns>`, `<id>`, and `<revision>` per `<page>` in current dumps.
- For deleted contributors, `<contributor>` holds a `<deleted />` element instead of username/id; anonymous edits use `<ip>` instead of `<username>/<id>`.
- In `<siteinfo>/<namespaces>` the main namespace entry is the empty self-closing `<namespace key="0" ... />`; localized names such as `Benutzer`, `Portal`, `Modul`, `TimedText`, and `Event` appear for higher keys.

## Revision Content
- `<text>` carries the latest revision body as MediaWiki markup; `xml:space="preserve"` means whitespace (including leading newlines) must be kept verbatim.
- The `bytes` attribute (when present) indicates length of the wikitext. Some dumps omit it—do not rely on it.
- `<text>` content may contain HTML character entities (`&lt;`, `&gt;`, `&amp;`, `&quot;`, `&apos;`) and numeric references (`&#160;` for non-breaking space, `&#x2013;` for en dash).
- `<sha1>` holds the content hash of the revision (base36); can be used for deduplication.
- Current dumps expose both `<parentid>` (previous revision) and `<origin>` (current revision id echo) inside `<revision>`; treat them as optional metadata fields.
- Observed `<text>` attributes include `bytes`, `sha1`, and `xml:space`; the `sha1` attribute mirrors the `<sha1>` element value that follows the text block.

## Siteinfo Details Relevant for Parsing
- `<siteinfo>/<namespaces>` lists namespace names and canonical forms via `<namespace key="" case="">` entries.
- `<siteinfo>/<case>` indicates the title normalization rules (usually `first-letter`).
- `<siteinfo>/<statistics>` may contain counts but can be ignored for content parsing.

## MediaWiki Markup Cues Inside `<text>`
- **Headings:** `== Ebene 2 ==`, `=== Ebene 3 ===`; level is the number of `=` pairs.
- **Templates:** `{{Vorlage|Parameter=...}}`; nested templates appear frequently.
- **Links:** `[[Artikel|Anzeigetext]]`, `[https://example.org Beschreibung]`, `<ref>Fußnote</ref>`.
- **Lists:** `*`, `#`, `;`, `:` denote unordered, ordered, definition, and indentation lists.
- **Tables:** `{|` starts a table, `|}` closes. Rows use `|-`, cells `|` or `!`.
- **Categories:** `[[Kategorie:Physik]]` typically at the end of the text.
- **Language links:** `[[en:Albert Einstein]]` etc. appear in interwiki sections (less relevant in modern dumps but may persist).
- **ISBN placements:**
  - Plain text references like `ISBN 978-3-03717-021-2` (often inside bibliographic list items or prose) are auto-verlinkt vom MediaWiki-Renderer.
  - Citation templates (z. B. `{{Literatur}}`, `{{Internetquelle}}`) expose parameters `|ISBN=` / `|isbn=` with raw numeric or hyphenated values (e.g. `| ISBN=978-3-7046-6258-3`).
  - Infobox-Vorlagen und Tabellen enthalten ISBNs ebenfalls als Parameterwerte oder Tabellenzellen.
  - Sequenzen `9783` ohne Bindestrich können echte ISBN-13 (kompakt notiert) oder Teilstrings von DOIs/Dateinamen sein (z. B. `doi:10.1515/9783839445495`, `Billy Wilders grave (978339409).jpg`), daher Kontextprüfung erforderlich.

## Encoding & Escaping Notes
- The dump is UTF-8 encoded. Treat the XML as byte-stream; do not assume ASCII-only.
- Named entities beyond the five XML predefined ones rarely appear; numeric references are common instead.
- `<text>` blocks may contain HTML-like tags (`<ref>`, `<math>`, `<nowiki>`, `<code>`, `<pre>`). MediaWiki treats some tags specially; `<nowiki>` suppresses parsing inside its span.
- `<nowiki>...</nowiki>` and `<pre>...</pre>` preserve literal text including `<` and `>`.

## Streaming Parser Considerations
- `<page>` elements can be parsed sequentially; keep a stack depth counter and stream tokens without loading the full document.
- Track `xml:space` and `xml:lang` attributes to avoid trimming content inadvertently.
- For entity decoding, implement fast lookup for the five XML entities plus numeric forms. MediaWiki rarely emits `&nbsp;` (use `&#160;`), but handle both.
- Skip comments (`<!-- ... -->`) and processing instructions as they do not affect content extraction.

## Future Notes To Capture
- Identify patterns for specific extraction tasks (ISBN regex, heading detection) and add them here as they become canonical.
- Document any namespace-specific quirks (e.g., `Portal:`, `Modul:`) when encountered.
- Record observations about templates that wrap target data (e.g., `{{Infobox Buch}}` for ISBN fields).
- Tooling: `./wikiscanner -isbnlocator dump.xml` schreibt Trefferzeilen als `seitentitel\ttemplate\toffset`; der `#SUMMARY`-Block listet Template-Namen mit Häufigkeit. Der Locator feuert auf Präfixe `978-`, `978`, `979` sowie auf beliebige ISBN-Strukturen (ISBN-10/13, Unicode-Bindestriche, geschützte Leerzeichen, vorausgehendes Label `ISBN`). Ausgabeziel kann via `>` oder `tee` umgeleitet werden.
- Whitelist: `./wikiscanner -isbnconfig summary minCount isbn_whitelist.tsv` konsolidiert den `#SUMMARY`-Abschnitt (auch wenn nur Leerzeichen statt Tabs vorliegen) und erzeugt ein nach Häufigkeit sortiertes Template-Ranking. Doppelte Namen behalten automatisch den größten Zählerwert; über `minCount` lässt sich der Long-Tail ausblenden.
- Extraktion (Auto): `./wikiscanner -isbnextract dump.xml [output.tsv]` verarbeitet den Dump end-to-end, sammelt ISBN-Kandidaten aus Text, Templates (`{{ISBN|…}}`, `isbn=`), Links (`Special:BookSources/…`, `Spezial:ISBN-Suche/…`) und markiert Unicode-Trennzeichen (`U+2010–U+2015`, `U+2212`, NBSP, schmale Leerzeichen). Ausgabeformat: `titel\ttemplate\thit_offset\tkind\tnormalized\traw\tvalid\tcontext`. `valid` signalisiert korrekte Prüfziffer (`1`) oder Fehler (`0`); Kandidaten ohne Bindestrich werden nur übernommen, wenn ein `ISBN`-Label oder ein einschlägiger Kontext vorliegt.
- Extraktion (Auto): `./wikiscanner -isbnextract dump.xml [output.tsv]` verarbeitet den Dump end-to-end, sammelt ISBN-Kandidaten aus Text, Templates (`{{ISBN|…}}`, `isbn=`), Links (`Special:BookSources/…`, `Spezial:ISBN-Suche/…`) und markiert Unicode-Trennzeichen (`U+2010–U+2015`, `U+2212`, NBSP, schmale Leerzeichen). Ausgabeformat: `titel\ttemplate\thit_offset\tkind\tnormalized\traw\tvalid\tcontext`. `valid` signalisiert korrekte Prüfziffer (`1`) oder Fehler (`0`); Kandidaten ohne Bindestrich oder slash-basierte Jahres-/Datumsangaben werden nur übernommen, wenn ein `ISBN`-Label oder ein einschlägiger Kontext vorliegt (BookSources-Link, ISBN-Template usw.).
- Extraktion (Hits): `./wikiscanner -isbnextract dump.xml hits.tsv out.tsv` verarbeitet weiterhin externe Trefferlisten. Ausgabeformat identisch zu Auto-Mode, inklusive `valid`-Flag und Kontextspalte.
