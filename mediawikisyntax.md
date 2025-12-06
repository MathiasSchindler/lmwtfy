# MediaWiki Syntax Handling for Plain Text Conversion

Goal: Convert MediaWiki markup to readable plain text, stripping formatting and structural elements that don't contribute to the main flow of text.

## Elements to Handle

### 1. Text Formatting
- **Bold/Italic**: `'''bold'''`, `''italic''`
  - **Action**: Remove delimiters, keep text.
  - Example: `'''Bold'''` -> `Bold`

### 2. Headings
- **Syntax**: `= H1 =`, `== H2 ==`, … up to `====== H6 ======`. Level is the **minimum** of leading and trailing `=` runs.
- **Action**: Strip leading/trailing `=` plus surrounding whitespace, keep the heading text on its own line.
- **Mismatches**: Lines like `=== Title ==` are treated as level 2 (min(3,2)=2). When running `wikiscanner -toc -check`, such mismatches are flagged on stderr.
- **Typical usage**: Wikipedia articles usually start at level 2; `-toc -check` also warns when a level ≥3 occurs before any level 2 heading.
- Example: `== History ==` -> `History`

### 3. Internal Links
- **Syntax**: `[[Target|Label]]`, `[[Target]]`
  - **Action**:
    - If `|` exists: Keep `Label`.
    - If no `|`: Keep `Target`.
  - **Trail Links**: `[[Target]]suffix` (e.g., `[[Dosen]]bier`)
    - **Action**: Append `suffix` to the link text immediately. Result: `Dosenbier`.
  - **Special Cases**:
    - `[[Kategorie:...]]` / `[[Category:...]]`: **Ignore** (remove completely).
    - `[[Datei:...]]` / `[[File:...]]` / `[[Image:...]]`: **Ignore** (remove completely).
      - *Note*: These tags often contain nested links in their description (e.g., `[[File:Name.jpg|Description with [[Link]] inside]]`). The parser must track nesting levels to find the correct closing `]]`.

### 4. External Links
- **Syntax**: `[http://example.com Label]`, `[http://example.com]`
  - **Action**:
    - With label: Keep `Label`.
    - Without label: **Ignore**.

### 5. Templates
- **Syntax**: `{{Template Name|...}}`
- **Action**: **Ignore** completely.
  - *Reasoning*: Templates are often infoboxes, navboxes, or metadata. Parsing them to text is very complex.
  - *Note*: Nested templates must be handled correctly to find the closing brace.

### 6. Tables
- **Syntax**: `{| ... |}`
- **Action**: **Ignore** completely (remove everything between start and end).

### 7. References / Footnotes
- **Syntax**: `<ref>...</ref>`, `<ref name="..." />`
- **Action**: **Ignore** completely (remove tags and content inside).

### 8. Lists
- **Syntax**: `*`, `#`, `:`, `;` at start of line.
- **Action**: Strip marker, keep text.

### 9. HTML Tags
- **Syntax**: `<div>`, `<span>`, `<br>`, etc.
- **Action**: Strip tags, keep content.
- **Exceptions**: 
  - `<gallery>...</gallery>`: **Ignore content**.
  - `<math>...</math>`: **Ignore content** (LaTeX is not plain text).
  - `<nowiki>...</nowiki>`: **Keep content** literally.

### 10. HTML Entities
- **Syntax**: `&nbsp;`, `&quot;`, `&#160;`, `&amp;`, `&lt;`, `&gt;`
- **Action**: Decode to UTF-8 characters.
- **Note**: Entities must be decoded *before* or *during* parsing to ensure they don't interfere with syntax (though rare) and to produce readable text. `&nbsp;` is very common.

### 11. Comments
- **Syntax**: `<!-- ... -->`
- **Action**: **Ignore**.

## Parser Strategy
- State machine to track nesting (e.g., links inside templates, templates inside links).
- Since we want to ignore tables and templates, we need to handle nested braces/brackets correctly to find the true end.
