# Guide

1. [Settings](#1-settings)
2. [Theme](#2-theme)
3. [Your own keys](#3-your-own-keys)
4. [Language servers](#4-language-servers)
5. [Search](#5-search)
6. [Safety](#6-safety)
7. [Problems](#7-problems)
8. [The code](#8-the-code)

## 1. Settings

Esc, Space, comma opens them. Save, and they apply. No restart, no ritual. Each line says what it does.

Try one without saving it: `:set soft-wrap false`.

## 2. Theme

`theme = "auto"` follows hyprminimal. Change the desktop theme and the editor changes too.
No hyprminimal? You get charcoal. It's dark. You'll live.

Pick another: Esc, Space, t. Move to preview, Enter to keep.

Change one colour:

```toml
[colors]
accent = "#d7729f"
```

## 3. Your own keys

```toml
[keys.all]                        # Insert and Normal
"C-j" = "join"

[keys.normal]
"space x" = ["save", "close"]     # two keys, two commands
```

`C-` is Ctrl, `S-` is Shift, `A-` is Alt. Command names: Alt+P. Turn a key off with `"nop"`.

Want more than keys? [LUA.md](LUA.md).

## 4. Language servers

They give suggestions, errors and rename. The editor finds them by itself. You only install them.
`hc --health` prints the right command for your distro. On Arch it's this:

| Language | Install |
|---|---|
| Python | `sudo pacman -S pyright` |
| JavaScript, TypeScript | `sudo pacman -S typescript-language-server` |
| C, C++ | `sudo pacman -S clang` |
| HTML, CSS, JSON | `sudo npm i -g vscode-langservers-extracted` |
| PHP | `sudo npm i -g intelephense` |

Servers in `node_modules` and `.venv` work too.

Use another one, or none:

```toml
[language.python]
lsp = "ruff server"               # "none" turns it off
formatter = "ruff format -"
```

A server often uses more memory than the editor. It closes with the editor.

## 5. Search

Ctrl+P matches the exact words you type: `menu` finds paths with `menu` in them. Add a space for more words.
Loose matching starts only when nothing matches exactly.

Hidden folders (`node_modules`, `.git`, `dist`…) come from the first file found:

1. `~/.config/hyprcode/ignore`
2. `~/.config/helix/ignore`
3. a built-in list

A project can have its own `.ignore` file. `!name` shows something again.

Letters next to file names, in tabs, the status line, the explorer and the file lists, are git's:
**M** modified, **A** added, **U** untracked, **D** deleted, **R** renamed, **!** conflict. A folder shows what changed inside it.

On a line changed since the last commit, the percentage in the status line is underlined:
green added, blue changed, red deleted. Alt+J / K goes to the next / previous change.

## 6. Safety

- Files that need root: just edit and save. It asks, then sudo asks.
- Closing a tab or quitting asks about unsaved files: save, discard or cancel.
- Files save when you leave the window. Turn off: `auto-save = false`.
- If the editor is killed, unsaved text comes back when you open the file again.
- If another program changes an open file, it reloads. If you changed it too, the editor asks you to choose.
- The explorer deletes to the trash.

## 7. Problems

| Problem | Fix |
|---|---|
| A key does nothing | Your terminal ate it. Use the Alt key or the Space menu: [KEYBINDINGS.md](KEYBINDINGS.md) |
| No suggestions | `hc --health` |
| Can't type | You are in Normal mode. Press Esc. Happens to everyone |
| Paste is empty | Install wl-clipboard (Wayland) or xclip (X11) |
| Colours look rough | Your terminal shows 16 or 256 colours. If it can do better: `export COLORTERM=truecolor` |
| Wrong language | `:language python` |

As your git editor: `git config --global core.editor hc`. Type `:cquit` to cancel a commit.

## 8. The code

Plain C, one library (pcre2). No framework was harmed, or used.

| File | What |
|---|---|
| `main.c` | Start, event loop |
| `text.c` | Text storage |
| `buffer.c` | Files, undo, save |
| `view.c` | Drawing, splits |
| `term.c` | Keys in, screen out |
| `syntax.c` | Languages, colours |
| `cmds.c` | Commands |
| `ui.c`, `picker.c` | Find bar, popups, lists |
| `lsp.c`, `git.c` | Language servers, git |
| `config.c` | Settings, keys, themes |
| `lua.c` | Your init.lua |
| `util.c`, `search.c` | Small tools, find |

```bash
make            # build
make test       # run all tests
```
