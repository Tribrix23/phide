# Phide — Non-AI Native IDE Polish & Craftsmanship Proposals

> **Scope & Philosophy:** 100% deterministic, zero-AI / zero-LLM native desktop polish built on Phide's **C++20 + Win32 + Direct2D/DirectWrite** architecture.  
> **Codebase-Verified:** Cross-checked against `src/**`, `include/phide/**`, `Features.md`, and `PLAN.md` so nothing below duplicates already-implemented features or previously listed roadmap items. Every proposal focuses on **tactile responsiveness, visual clarity, and everyday developer ergonomics** with near-zero memory overhead.

---

## Tier 1 — Everyday Editor Feel & Visual Polish

### 1. 3-Lane Scrollbar Overview Ruler (`EditorCanvas`)
- **Current Gap:** `EditorCanvas.cpp` (around line 7560) currently renders only BetterComment tag ticks inside the vertical scrollbar track when the Minimap is hidden. Errors, warnings, search matches, Git diff lines, bookmarks, and multi-cursors are invisible once scrolled off-screen.
- **Proposed Polish:**
  - Divide the `14px` vertical scrollbar track into three crisp Direct2D sub-lanes:
    - **Left Lane:** Git diff markers (green added, blue modified, red deleted).
    - **Center Lane:** Active Find matches, word-occurrence highlights, bookmarks, and thin horizontal hairlines for every active caret.
    - **Right Lane:** Red Error ticks and amber Warning ticks—clicking a tick jumps smoothly to that diagnostic line.
- **Memory / CPU Impact:** **Zero extra memory**—reads `doc.diagnostics`, `doc.gitLineDiff`, and `doc.findMatches` already in memory during `Render()`.

---

### 2. Live Linked Editing for Paired HTML / JSX / TSX / PHP Tags
- **Current Gap:** `AppConfig::enableLinkedEditing` (`editor.linkedEditing`) already exists in `AppConfig.hpp` and `SettingsView.cpp`, yet has **zero runtime implementation** in the editor.
- **Proposed Polish:**
  - When the cursor rests inside an opening tag name (e.g., `<section className="...">` in `.html`, `.jsx`, `.tsx`, `.xml`, or `.php`), draw a subtle dotted underline beneath its matching closing `</section>` tag.
  - Typing, backspacing, or pasting inside the opening tag name mirrors the exact edit onto the matching closing tag synchronously within a **single atomic Undo step**.
  - Gracefully disengages the moment the user types whitespace, `/`, or `>`.
- **Memory / CPU Impact:** Scans at most ~200 visible/nearby lines around the active caret; **0 bytes** of persistent background state.

---

### 3. `Ctrl+Click` Document Links & Rich Inline Asset / Path Hover Cards
- **Current Gap:** `TerminalPanel` supports `Ctrl+Click` links, whereas string paths and URLs inside `EditorCanvas` (`import "@/lib/auth"`, `<img src="/logo.png" />`, `url('../hero.webp')`, `require './db.php'`, `https://...`) are plain text.
- **Proposed Polish:**
  - **Clickable Paths & Aliases:** Holding `Ctrl` underlines relative paths, `tsconfig.json` path aliases (`@/*`), PHP includes, and `http(s)://` URLs. `Ctrl+Click` opens the resolved file—or, if the relative file does not exist yet, offers a 1-click **"Create `<path>`"** action.
  - **Instant WIC Image / SVG Hover Card:** Hovering a local `.png`, `.jpg`, `.webp`, `.ico`, or `.svg` string renders a compact Direct2D preview thumbnail showing pixel dimensions (`width × height`), file size, and aspect ratio.
- **Memory / CPU Impact:** Decodes hovered thumbnails lazily on demand via Windows Imaging Component (WIC) and releases the bitmap as soon as the hover closes.

---

### 4. Clipboard Ring & Masked Paste History Popover (`Ctrl+Alt+V`)
- **Current Gap:** Copying a new line overwrites the previous clipboard entry permanently (`Ctrl+V` only pastes the latest OS clipboard text, while `Ctrl+Shift+V` toggles Markdown Preview).
- **Proposed Polish:**
  - Maintain an in-process ring buffer of the last **20 copied/cut snippets** (with line count, source filename badge, and timestamp).
  - Pressing `Ctrl+Alt+V` opens a compact floating Direct2D picker at the caret: type to filter, press `1–9` for instant paste, or pin frequently reused snippets for the session.
  - **Privacy-Aware:** Automatically respects Phide's `Mask: ON` mode so copied `.env` secrets are masked in the preview UI and never written to disk.
- **Memory / CPU Impact:** Capped at `20 × 32 KB` (`<= 640 KB` worst-case RAM).

---

## Tier 2 — Tab, Route & Project Navigation Polish

### 5. Smart Tab Disambiguation & Framework Route Jumper (`page.tsx` / `route.ts` / `index.php`)
- **Current Gap:** In Next.js App Router, PHP, or modular web projects, opening `app/faculty/login/page.tsx`, `app/faculty/dashboard/page.tsx`, and `app/page.tsx` produces three identical **`page.tsx`** tabs in the tab bar.
- **Proposed Polish:**
  - **Automatic Disambiguated Tab Labels:** Whenever two or more open tabs share the same filename (`page.tsx`, `layout.tsx`, `route.ts`, `index.php`, `index.ts`), automatically append the distinguishing parent folder in muted secondary text: `page.tsx — faculty/login` and `page.tsx — faculty/dashboard`.
  - **URL Route Mode in Quick Open (`Ctrl+P` → type `/`):** Typing a leading `/` in `QuickOpenModal` lists discovered web/API routes (`/faculty/login`, `POST /api/auth`, FastAPI `@app.get(...)`, Express `router.post(...)`, Laravel/PHP routes) so you can navigate by URL path—or press `Alt+Enter` on an API route to open it directly in `ApiTesterView`.
- **Memory / CPU Impact:** Tab disambiguation runs in $O(T)$ over open tabs (`< 0.01 ms`); route index reuses the existing workspace file tree.

---

### 6. `package.json` / `composer.json` / `pyproject.toml` Inline Script Lenses & Lockfile Badges
- **Current Gap:** Opening `package.json` or `composer.json` displays raw JSON, requiring users to switch to Task Runner or Terminal to run scripts or check which version of a package is actually installed on disk.
- **Proposed Polish:**
  - Render native Direct2D **CodeLens pills** directly above `"scripts"` entries in `package.json` / `composer.json`: **`▶ Run`** | **`🐞 Debug`** (automatically switching to **`⏹ Stop (Port 3000)`** when that script is currently active).
  - Render subtle inline version annotations next to `"dependencies"` / `"devDependencies"` read directly from local `node_modules/<pkg>/package.json` or `composer.lock` (e.g., `→ 15.1.0 installed` or a warning badge `⚠ not installed — click to install`).
- **Memory / CPU Impact:** Zero network requests; reads only local `package.json` metadata when `package.json` is the active tab.

---

### 7. Dev-Server Pill Popover: Port Inspector, LAN URL & Vector QR Preview
- **Current Gap:** Phide already surfaces a sleek floating status toast when a dev server is active (e.g., `● Next.js Server · Port: 3000`), but testing on a phone over Wi-Fi, freeing a stuck port (`EADDRINUSE`), or jumping to the server's terminal requires manual steps.
- **Proposed Polish:**
  - Clicking the active dev-server pill opens a crisp native popover with:
    1. **Open in Browser** & **Copy Local / LAN URL** (`http://192.168.x.x:3000` resolved via WinSock/IPHelper).
    2. **Offline Vector QR Code** drawn natively in Direct2D (`~250` lines of C++, zero external dependencies or network calls) so you can scan and test responsive layouts on a phone immediately.
    3. **Jump to Server Terminal** & **Restart / Free Port** (cleanly terminating orphaned `node.exe` / `php.exe` listeners holding the port).
- **Memory / CPU Impact:** Computed only when clicking the pill; **0 MB** idle overhead.

---

## Tier 3 — Git, Search & Refactoring Polish

### 8. Interactive Gutter Quick-Diff Peek (Inline Hunk Stage / Revert / Copy)
- **Current Gap:** `EditorCanvas` draws colored Git diff bars in the line-number gutter (`doc.gutterDiffBarHits`) and `DrawerPanel` already implements `StageHunkPatchAsync`, yet clicking a gutter bar does not open an inline diff peek inside the editor.
- **Proposed Polish:**
  - Clicking any green, blue, or red Git gutter bar expands an inline mini-diff card directly below that hunk showing the `HEAD` lines vs. current buffer lines, with 1-click buttons:
    - **`+ Stage Hunk`** (calls existing `StageHunkPatchAsync`)
    - **`↶ Revert Hunk`** (applies through `Buffer` so `Ctrl+Z` can still undo an accidental revert!)
    - **`Copy Original Code`**
- **Memory / CPU Impact:** Reuses `doc.gitLineDiff` already computed for the active tab.

---

### 9. Multi-File Search & Replace Staging Preview + Single-Click Workspace Undo
- **Current Gap:** Project-wide text/regex replacement across dozens of files is stressful without per-match opt-out checkboxes and a single atomic undo.
- **Proposed Polish:**
  - Add a **"Preview Replacements"** split view when running Replace-in-Files:
    - File tree on the left with per-file and per-match `[x]` checkboxes (easily uncheck matches in comments, tests, or docs).
    - Side-by-side / inline word-level red/green preview on the right.
    - Records pre-replace snapshots in `LocalTimeline` / `ExplorerUndoManager` so **`Undo Last Workspace Replace`** restores every modified closed and open file in one click.
- **Memory / CPU Impact:** Streams matches only for files matching the search query; snapshots are released once cleared or superseded.

---

### 10. Smart Drag-Drop Imports & Cross-Tab Auto-Import on Paste
- **Current Gap:** Dragging a component/script/image from Explorer into the editor opens the file instead of inserting an import/tag when holding `Shift`, and pasting JSX/TS/PHP/Python code copied from another tab leaves imported symbols behind.
- **Proposed Polish:**
  - **`Shift + Drag` from Explorer into Editor:** Drops a clean relative path statement tailored to the target file language (`import Foo from "./Foo"` in TS/JS, `<img src="..." alt="" />` in HTML/JSX, `require_once __DIR__ . '/...'` in PHP).
  - **Paste Import Carry-Over:** When copying lines in Tab A and pasting into Tab B, compare referenced identifiers against Tab A's top-of-file imports and show a subtle floating pill (`Alt+Enter` to accept, `Esc` to ignore): *"Import `authenticateFaculty`, `FormEvent`?"*.
- **Memory / CPU Impact:** Inspects only the two open buffers involved in the copy/paste action.

---

## Tier 4 — Debugging, Inspection & Layout Polish

### 11. Selection-Scoped Local History Scrubber ("Time Travel for One Function")
- **Current Gap:** `LocalTimeline` captures save snapshots (`file_history`), but tracking down when a specific 15-line function broke requires scanning full-file diffs.
- **Proposed Polish:**
  - Select any range of lines → right-click **`Selection History...`**.
  - Opens a focused peek view with a horizontal Direct2D timeline scrubber showing **only** local saves and Git commits that actually touched those exact lines, with **`Restore These Lines`** to bring back an earlier version without touching the rest of the file.
- **Memory / CPU Impact:** Reads existing `.phide` timeline snapshots on demand in a background worker.

---

### 12. Persistent Git-Safe Workspace Scratchpads (`Ctrl+Alt+N`) & Named Layout Presets
- **Current Gap:** Temporary SQL queries, JSON payloads, or calculation snippets either sit in fragile `Untitled` tabs or risk being committed to Git if saved in the repo; switching between coding vs. debugging panel layouts requires manual resizing.
- **Proposed Polish:**
  - **Workspace Scratchpads (`Ctrl+Alt+N`):** Instant scratch tabs stored automatically under `.phide/scratch/` (never tracked by Git) with language-mode switching (`.tsx`, `.ts`, `.php`, `.py`, `.sql`, `.json`, `.md`) and instant execution via Phide's runner.
  - **Layout Presets (`F1` / Top Bar):** One-click switch between **Code Focus** (maximizes editor), **Full-Stack Split** (Editor + Terminal + Server/DB), and **Review / Diff** layouts—saving custom split ratios per workspace.
- **Memory / CPU Impact:** Plain lightweight files in `.phide/scratch/` + ~200 bytes in `AppConfig`.

---

## Recommended Top 5 "Quick-Win" Polish Priorities

| Priority | Feature | Why Start Here | Effort |
| :--- | :--- | :--- | :---: |
| **1** | **#5 Smart Tab Disambiguation (`page.tsx — faculty/login`)** | Immediately eliminates identical-tab confusion in Next.js, PHP, and Node apps. | Small |
| **2** | **#1 3-Lane Scrollbar Overview Ruler** | Makes errors, search hits, and Git edits visible across the whole file at a glance with 0 extra RAM. | Small |
| **3** | **#2 Live Linked Editing for HTML/JSX Tags** | Wires up the existing `editor.linkedEditing` setting and makes JSX/HTML editing feel Effortless. | Small–Med |
| **4** | **#8 Interactive Gutter Quick-Diff Peek** | Connects existing `gutterDiffBarHits` + `StageHunkPatchAsync` into a seamless inline Git workflow. | Medium |
| **5** | **#7 Dev-Server Pill Popover + Vector QR & Port Free** | Supercharges Phide's existing dev-server pill for local/mobile web testing and port cleanup. | Small–Med |
