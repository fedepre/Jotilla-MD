# <img src="assets/jotilla.png" width="38" height="38" alt="Jotilla MD icon"> Jotilla MD — Markdown Sticky Notes with Cloud Sync

Native, lightweight desktop sticky notes for **macOS** and **Windows** — stored as plain **UTF-8 Markdown (`.md`)** files with YAML frontmatter, automatic **Cloud Drive sync**, and **tag-based folder routing**.

> **Open-source fork of [GarauGarau/Jotilla](https://github.com/GarauGarau/Jotilla)** by **Alessio Garau** (MIT License).
> Built with gratitude on top of the original native C / AppKit / Win32 architecture.

![Jotilla to Jotilla MD evolution](docs/screenshots/jotilla-evolution.png)

---

## What's Different from Classic Jotilla?

| Feature | Classic Jotilla | Jotilla MD |
|---|---|---|
| **Storage format** | `.txt` + `.rtf` + `notes.ini` in a single archive | Plain **UTF-8 `.md` files** with YAML frontmatter (`YYYYMMDD - Title.md`) |
| **External tools & AI** | App-managed archive | Directly readable & editable by **Obsidian, VS Code, Git, and AI agents** (unknown YAML keys preserved) |
| **Cloud Sync (Mac ↔ Win)** | Manual archive folder | **Cloud Drive Folder** (Google Drive, OneDrive, iCloud, Dropbox) with shared relative `Jotilla-MD/routes.json` |
| **Tag Folders** | Tags for filtering only | Link any `#tag` to a specific folder — notes physically move to that folder and sync across devices |
| **Live File Watcher** | Manual reload (`F5` / `Cmd+R`) | Native **`FSEvents`** (macOS) & **`ReadDirectoryChangesW`** (Windows) with silent reload and conflict banner |
| **Pin on top** | — | **Pin button** in every note's title bar (always-on-top floating window, persisted per note) |
| **Shortcut Hint (`?`)** | — | Built-in **`?` button** on every note showing all formatting, checklist, and navigation shortcuts |
| **Markdown formatting** | Rich text + basic `#Title` | Live `#` / `##` / `###` headings, `**bold**`, `*italic*`, `<u>underline</u>`, `~~strike~~`, and interactive `- [ ]` / `- [x]` checklists |

---

## How Cloud Sync & Tag Folders Work (3 Simple Steps)

1. **Choose your Cloud Drive Folder:** Open **Sync & Folders** from the menu bar (macOS) or tray icon (Windows) and pick your Google Drive, OneDrive, iCloud Drive, or Dropbox folder.
2. **Default Notes Folder (Inbox):** Untagged notes are saved automatically in `Jotilla-MD/Inbox` (customizable to any folder inside your Cloud Drive).
3. **Link `#tags` to Folders:** In **Tag Folders**, map a tag (e.g. `#work` or `#client-a`) to any folder:
   - **Blue cloud / `Cloud`:** Inside your Cloud Drive — synced automatically between your Mac and Windows PC.
   - **Orange icon / `Local`:** Outside your Cloud Drive — kept strictly local on that device.
   - If you connect your Cloud Drive later, **Move to Cloud** promotes local folders inside your Cloud Drive with one click.

---

## Keyboard Shortcuts

Click the **`?`** button in any note's title bar to view shortcuts at any time.

| Action | macOS | Windows |
|---|---|---|
| New note (global) | **Ctrl + Option + Cmd + N** | **Ctrl + Alt + +** |
| New note (in app) | **Cmd + N** | **Ctrl + N** |
| Open Note Explorer | **Cmd + E** | **Ctrl + E** |
| Search notes & tags | **Cmd + F** | **Ctrl + Shift + F** |
| Sync & Folders | **Cmd + ,** | **Ctrl + ,** |
| Edit tags | **Cmd + T** | **Ctrl + T** |
| Assign calendar day | **Cmd + D** | **Ctrl + D** |
| Color palette (80 palettes) | **Cmd + P** / right-click text | Right-click text |
| Bold / Italic / Underline | **Cmd + B / I / U** | **Ctrl + B / I / U** |
| Strikethrough | **Cmd + Shift + X** | **Ctrl + Shift + X** |
| Headings 1 / 2 / 3 / Body | **Cmd + 1 / 2 / 3 / 0** | **Ctrl + 1 / 2 / 3 / 0** |
| Toggle checklist | **Cmd + L** | **Ctrl + L** |
| Resize note / font size | **Cmd + + / −** or **Cmd + wheel** | **Ctrl + + / −** or **Ctrl + wheel** |
| Reload external edits | **Cmd + R** | **F5** |

---

## Building from Source

Both platforms share a pure **C17** core (`src/core/`) with zero external runtime dependencies.

### macOS (macOS 13+, Apple Silicon / Intel)

Requires Xcode Command Line Tools (`xcrun clang`).

```sh
make              # Build build/macos/<arch>/Jotilla MD.app
make test-core    # Run C17 core unit tests (md_doc, md_format, config_routes)
make test         # Run macOS store, watcher, and sync tests
make ui-test      # Run native AppKit UI tests
make analyze      # Run Clang Static Analyzer
make smoke-test   # Launch portable smoke test
make package      # Build universal .pkg and portable .zip in dist/macos/
```

### Windows (Windows 10/11, x64)

Requires Visual Studio Build Tools with C/C++ and the Windows SDK.

```cmd
build.cmd             :: Build dist\Jotilla-MD.exe and dist\Jotilla-MD-Setup-x64.exe
build.cmd test        :: Run C17 core + Windows M7a/M7b + setup + calendar tests
build.cmd analyze     :: Run MSVC /W4 /WX /analyze static analysis
```

---

## License & Credits

Licensed under the **MIT License** — see [LICENSE](LICENSE).

- Original project: **[GarauGarau/Jotilla](https://github.com/GarauGarau/Jotilla)** — Copyright (c) 2026 **Alessio Garau**.
- `Jotilla MD` preserves the original MIT license and attribution while extending the codebase with Markdown + YAML frontmatter storage, cross-platform Cloud Drive sync, tag folder routing, native file watchers, Pin on top, and the shortcuts hint overlay.
