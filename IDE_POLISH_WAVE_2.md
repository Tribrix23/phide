# Phide — Wave 2 Native Craftsmanship & Feature Proposals (Zero-AI, Zero-Bloat)

> **Scope & Philosophy:** 100% deterministic, zero-AI / zero-LLM native C++20 + Win32 + Direct2D/DirectWrite polish and developer power tools.  
> **Codebase-Audited:** Cross-checked against `Features.md`, `IDE_POLISH_PROPOSALS.md` (Wave 1, #1–#12), `include/phide/**`, and `src/**` so **nothing below duplicates features already built**. Every item targets concrete gaps verified directly in the current source code while keeping idle memory and UI-thread latency near zero.

---

## Tier 1 — Everyday Editor & Navigation Craftsmanship

### 1. Interactive Breadcrumbs Sibling File & Outline Symbol Picker
- **Verified Current Gap:** `EditorCanvas.cpp` (lines `2673–2700`) already computes `m_breadcrumbHits` (`bounds`, `resolvedPath`, `isFolder`, `isSymbolTail`) on every frame, yet `Window.cpp` only hit-tests `HitTestBreadcrumbErrorBadge`—clicking folder, file, or `[fn]` symbol segments in the Breadcrumbs bar currently does nothing.
- **Proposed Polish:**
  - **Folder / File Segment Click:** Opens a fast, keyboard-filterable Direct2D dropdown listing sibling files and folders in that directory (with file-type icons and Git status badges) so you can hop between `page.tsx`, `layout.tsx`, `loading.tsx`, and `globals.css` in one click.
  - **Symbol Tail Click (`[fn]`, `[cst]`, `[cls]`):** Opens an instant symbol-outline dropdown for the current file, highlighting the symbol under the caret and jumping smoothly on `Enter` or click.
- **Memory / CPU Impact:** **Zero idle RAM**—reuses `m_breadcrumbHits` and `m_activeOutlineSymbols` already in memory; directory listing runs lazily only when a segment is clicked.

---

### 2. Visual `Ctrl+Tab` MRU Switcher Card & Smart Tab Hygiene
- **Verified Current Gap:** In `Window.cpp` (lines `29162–29170`), `Ctrl+Tab` immediately cycles `cmd_next_tab` in static left-to-right tab bar order rather than Most-Recently-Used (MRU) order, and offers no visual overview when jumping across 10+ open tabs.
- **Proposed Polish:**
  - **MRU Quick Switcher:** Holding `Ctrl` and pressing `Tab` opens a crisp Direct2D two-column overlay: **Recent Editor Tabs** on the left (ordered by true MRU recency so a single `Ctrl+Tab` toggles between your last two active files) and **Panels / Special Views** (Graph, API Tester, Terminal, ERD) on the right. Releasing `Ctrl` activates the selected item.
  - **Tab Context Hygiene:** Add **Close Unmodified (Saved) Tabs**, **Close Tabs to the Right**, and optional **Color-Coded Tab Accent Stripes** (Blue / Emerald / Amber / Purple) to visually group related tabs.
- **Memory / CPU Impact:** A lightweight MRU vector of open document paths (`< 4 KB` RAM).

---

### 3. Explorer Smart File Nesting & Pinned Favorites Strip
- **Verified Current Gap:** `DrawerPanel` renders directories as flat lists, causing modern web/C++ roots (`package.json`, `package-lock.json`, `tsconfig.json`, `tsconfig.tsbuildinfo`, `next-env.d.ts`, `eslint.config.mjs`) and co-located files (`Card.tsx`, `Card.module.css`, `Card.test.tsx`) to crowd the Explorer tree, while key files (`db.ts`, `schema.sql`) scroll out of sight in deep folders.
- **Proposed Polish:**
  - **Collapsible File Nesting:** Automatically nest lockfiles, `.d.ts` build outputs, `.test.*` specs, and `.module.css` styles beneath their parent file with a subtle count pill (`package.json ▸ 4`) that expands/collapses inline.
  - **Pinned Favorites Section:** Right-click any file → **Pin to Top of Explorer** to keep your 3–8 most-used project files anchored in a compact `PINNED` strip above the folder tree (persisted in `.phide/pinned_files.json`).
- **Memory / CPU Impact:** Computed during Explorer tree flattening ($O(N \log N)$); zero extra filesystem watchers.

---

### 4. Split-Editor Synchronized Scrolling ("Lock Scroll") & 1-Click Swap Panes
- **Verified Current Gap:** `Window.cpp` (line `38113`) implements `markdownSyncScroll` only between Markdown source and preview, whereas side-by-side split editor groups (`m_editorGroups`) always scroll independently when comparing similar components, `.env` vs `.env.example`, or localization files.
- **Proposed Polish:**
  - Add a compact **Lock Scroll (`🔗`)** toggle and **Swap Left/Right Panes (`⇄`)** button in the split-group tab header.
  - When Lock Scroll is active, wheel/scrollbar scrolling in one split pane smoothly scrolls the paired split pane in lockstep (line-for-line or proportional), with instant 1-click unlock.
- **Memory / CPU Impact:** **0 bytes** extra memory—pure scroll-delta forwarding across active `m_editorGroups`.

---

## Tier 2 — Diff, Git Graph & Diagnostics Polish

### 5. Side-by-Side Diff Polish: Intra-Line Character Highlights, Expandable Context & Center-Divider Actions
- **Verified Current Gap:** `EditorCanvas.cpp` (`RenderDiffView`, lines `14955–15030`) highlights whole added/deleted lines and collapses `> 8` unchanged lines into `❊ N hidden lines ❊` (line `14982`), but:
  1. Modified lines highlight the entire row uniformly, making 2-character fixes inside long JSX/SQL strings hard to spot.
  2. `❊ N hidden lines ❊` banners are static text and cannot be clicked to expand surrounding context.
  3. Staging or reverting an individual hunk inside Side-by-Side Diff View lacks 1-click gutter/divider buttons and `F7` / `Shift+F7` Next/Previous Hunk navigation.
- **Proposed Polish:**
  - **Intra-Line Token Diff:** Compute character/word-level diff spans **only for visible rows on screen**, rendering crisp higher-contrast red/green highlights on the exact changed characters.
  - **Interactive Context Expansion:** Make `❊ N hidden lines ❊` clickable (`IDC_HAND`) to reveal 20 lines or the full unchanged block on demand.
  - **Center-Divider Hunk Controls & `F7` Jumper:** Draw compact `+` (Stage Hunk) and `↶` (Revert Hunk) buttons along the center divider between `(Index)` and `(Working Tree)`, plus `F7` / `Shift+F7` to jump between hunks.
- **Memory / CPU Impact:** Word-level diff runs strictly on the ~35–50 visible viewport lines (`< 0.05 ms` per frame); **0 MB** extra RAM.

---

### 6. Git Commit Graph Live Filter Bar & `Ctrl+Click` Two-Commit Diff (`DrawerPanel`)
- **Verified Current Gap:** `DrawerPanel`'s Source Control Graph displays branch lanes, `Outgoing Changes`, and single-commit diffs (`ci.openChangesBtnBounds`), but finding when a feature/author committed or comparing two arbitrary commits (e.g., `HEAD` vs. 6 commits ago, or `main` vs. `origin/master`) requires terminal commands.
- **Proposed Polish:**
  - **Instant Graph Search:** Add a compact toggleable filter input in the Graph header (`Filter by message, @author, hash, or path...`) that filters `m_gitCommits` live as you type.
  - **`Ctrl+Click` Any Two Commits to Compare:** Select Commit A and `Ctrl+Click` Commit B in the Graph to open a full non-blocking multi-file Side-by-Side Diff View showing the net changes between those two commits (reusing our background async diff pipeline so large diffs never freeze the UI).
- **Memory / CPU Impact:** In-memory commit filtering takes `< 0.1 ms`; two-commit diff runs asynchronously off the UI thread.

---

### 7. Problems Panel "Git-Changed Only" Mode & 1-Click Rule Actions
- **Verified Current Gap:** In `Window.cpp` (lines `1325–1333`), the Problems toolbar filters by `All`, `Errors`, `Warnings`, `Info`, and `Current File`. In established repositories with dozens of pre-existing warnings, diagnostics introduced by your current edits get buried.
- **Proposed Polish:**
  - Add a **`Git Changed`** toggle pill in the Problems header that filters diagnostics strictly to files (and optionally modified hunk ranges) currently dirty/modified in Git.
  - Add quick hover actions on each diagnostic row: **Copy Diagnostic (`file:line — message`)** and **Suppress on Line** (inserting the language-appropriate `// eslint-disable-next-line`, `# noqa`, or `// @ts-expect-error` via undoable `Buffer` edit).
- **Memory / CPU Impact:** Set intersection over already-cached `m_gitChanges` (`< 0.02 ms`, `0 KB` extra RAM).

---

## Tier 3 — Web, API, Terminal & Data Inspection Power Tools

### 8. CSS Custom Property (`var(--token)`) Live Swatches, Theme Split-Preview & Jump (`ScanLineColors`)
- **Verified Current Gap:** `EditorCanvas::ScanLineColors` (`EditorCanvas.cpp:492`) renders inline color boxes for `#hex`, `rgb()`, `hsl()`, and Tailwind classes, but CSS custom properties like `var(--primary)` or `var(--accent-gold)` defined in `globals.css` / `:root` appear as plain text without swatches or resolved previews.
- **Proposed Polish:**
  - Incrementally index `--*` custom properties from workspace `.css` / `.scss` files (`:root` and `.dark` scopes).
  - Render inline color swatches next to `var(--...)` usages across `.css`, `.tsx`, `.jsx`, and `.html`—showing a **diagonal split swatch** when a variable has distinct light (`:root`) and dark (`.dark`) colors!
  - Show resolved CSS value + pixel equivalent on hover, autocomplete `--*` tokens after typing `var(-`, and support `Ctrl+Click` to jump to the `:root` definition.
- **Memory / CPU Impact:** Compact map of ~50–300 workspace CSS variables (`< 24 KB` RAM), updated only when `.css` files save.

---

### 9. `.http` / `.rest` Editor Request Files with `▶ Send Request` CodeLens → `ApiTesterView`
- **Verified Current Gap:** `ApiTesterView` (`ApiTesterView.hpp`) provides a complete async WinHTTP client, auth modes, and environments, yet teams cannot keep version-controlled `api.http` / `requests.rest` files in their repo and execute endpoints directly from the code editor.
- **Proposed Polish:**
  - Add syntax highlighting for `.http` / `.rest` files (`###` request separators, HTTP verbs, headers, `{{envVar}}` placeholders, JSON bodies).
  - Render native Direct2D CodeLens above every request block: **`▶ Send Request`** | **`Open in API Tester`** | **`Copy as cURL`**.
  - Clicking **`▶ Send Request`** executes asynchronously via `ApiTesterView`'s WinHTTP engine, displaying an inline status pill (`200 OK · 38 ms · 2.1 KB`) and opening the formatted JSON/Headers response in a side split.
- **Memory / CPU Impact:** **Zero background overhead**—parses only open `.http`/`.rest` buffers and reuses `ApiTesterView`'s existing WinHTTP worker.

---

### 10. Terminal Command Blocks: Exit-Code Gutter Dots, Duration Badges & `Ctrl+Up`/`Down` Prompt Jump
- **Verified Current Gap:** `TerminalPanel` (`TerminalPanel.hpp`) supports multiple shells, clickable URLs, and compiler problem matchers, but scrolling back through a 1,000-line build/test log has no visual markers showing where each command started, whether it exited `0` or failed, or how long it took.
- **Proposed Polish:**
  - Record lightweight command-block boundaries when commands are submitted in `TerminalPanel`:
    - Draw a crisp **green** (exit `0`) or **red** (non-zero) dot in a slim left gutter next to each prompt line, plus a muted duration badge (`1.4s` / `Exit 1 · 6.2s`).
    - **`Ctrl+Up` / `Ctrl+Down`** snaps scroll position cleanly between previous/next command prompts.
    - Hovering a command block header offers **1-Click Copy Output** (clean, ANSI-stripped output of just that single command) and **Re-run Command**.
- **Memory / CPU Impact:** `24 bytes` per executed command block in `TerminalPanel` (`< 5 KB` for hundreds of commands).

---

### 11. Structured Viewers Power Pack: Hex Data Inspector, JSONPath Copy & CSV SQL/Stats (`StructuredViewers`)
- **Verified Current Gap:** `StructuredViewers.hpp` / `StructuredViewers.cpp` already provide fast bounded-memory viewers for **Hex/Binary** (`kHexPageBytes = 32 KB`), **JSON Tree** (`jsonNodes`), and **CSV/TSV Table** (`csvSortCol`), but lack inspection/export utilities:
  - Clicking a byte in Hex (`hexSelectedOffset`, line `1114`) highlights the row without decoding multi-byte integers/floats/timestamps.
  - Selecting a node in JSON Tree (`jsonSelectedVisIdx`, line `1405`) has no JSONPath bar or copy/schema actions.
  - CSV Table supports sorting/filtering, without column aggregations or SQL/Markdown export.
- **Proposed Polish:**
  - **Hex Data Inspector Bar:** Live bottom strip decoding bytes at `hexSelectedOffset` as Little/Big-Endian `int8`, `uint8`, `int16`, `int32`, `int64`, `float32`, `float64`, `UTF-8`, and `Unix Epoch`.
  - **JSON Tree Path & Schema Bar:** Sticky breadcrumb (`$.data.items[2].price`) + 1-click **Copy JSONPath**, **Copy Subtree**, and **Copy TypeScript Interface**.
  - **CSV Column Stats & Export:** Clicking any CSV column shows instant `Rows / Numeric Sum / Avg / Min / Max` in the toolbar + 1-click **Export Filtered Rows as SQL `INSERT INTO`** or **Markdown Table**.
- **Memory / CPU Impact:** Pure $O(1)$ / $O(\text{visible})$ computation over existing `StructuredViewerState` buffers (`0 bytes` extra file memory).

---

### 12. Inline Regex Sub-Token Colorizer & Caret Quick-Test Pill
- **Verified Current Gap:** Regular expression literals (`/^[a-z0-9._%+-]+@[a-z0-9.-]+\.[a-z]{2,}$/gi`) in `.ts`, `.tsx`, `.js`, `.php`, and `.py` render in one flat color, making nested groups, escapes, and quantifiers error-prone to read or test without leaving the file.
- **Proposed Polish:**
  - Distinctly colorize character classes `[...]`, quantifiers `+ * ? {n,m}`, anchors `^ $ \b`, and capture groups `(...)` inside regex literals during line tokenization.
  - When the caret rests inside a regex literal, surface a subtle **`Test Regex`** pill (`Alt+R`) that expands a compact floating Direct2D test input right below the line—highlighting live match spans and `$1..$9` capture groups as you type!
- **Memory / CPU Impact:** Tokenizes only visible lines and runs `std::wregex` strictly on the single regex under the caret when opened; **0 MB** idle memory.

---

## Recommended Top 5 Quick-Win Implementation Order

| Priority | Proposal | Why It Shines Immediately | Effort | Memory Cost |
| :---: | :--- | :--- | :---: | :---: |
| **1** | **#1 Interactive Breadcrumbs Sibling & Symbol Picker** | Wires up `m_breadcrumbHits` that `EditorCanvas` already computes every frame! | Small | `0 KB` idle |
| **2** | **#5 Side-by-Side Diff Intra-Line Highlights & Expandable Context** | Makes reviewing changes in `page.tsx` / large files dramatically clearer and interactive. | Small–Med | `0 KB` idle |
| **3** | **#2 Visual `Ctrl+Tab` MRU Switcher & Tab Hygiene** | Makes switching between active files effortless and fixes linear `Ctrl+Tab` order. | Small | `< 4 KB` |
| **4** | **#8 CSS `var(--token)` Live Swatches & Jump** | Extends `ScanLineColors` so modern CSS variables & dark/light tokens get real swatches. | Small–Med | `< 24 KB` |
| **5** | **#3 Explorer Smart File Nesting & Pinned Favorites** | Declutters Next.js/TS/PHP project roots and keeps core files 1 click away. | Medium | `< 8 KB` |
