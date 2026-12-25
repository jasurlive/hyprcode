# hyprcode

<img width="60%" alt="image" src="https://github.com/user-attachments/assets/d77f50e4-8ea7-4598-9c1a-f329a30e5de8" />

<img width="60%" alt="image" src="https://github.com/user-attachments/assets/50f51e5f-9aab-403b-83df-58352d2f9fc2" />

A code editor for the terminal. Small, fast, quiet.

You open it and type. Groundbreaking, we know.
Keys work like VS Code, Ctrl+K cuts like nano, and Esc gives you Helix.
It matches [hyprminimal](https://github.com/jasurlive/hyprminimal), and looks fine without it.

## Install

```bash
cd hyprcode && ./install.sh
```

Any Linux: Arch, Debian, Ubuntu, Fedora, openSUSE, Alpine, Void, and the old server nobody dares to reboot.
It asks before installing anything. `./uninstall.sh` removes it with its settings, history and backups of unsaved files, after showing you the list. No hard feelings.

## Use

```bash
hc                  # explore this folder
hc file.py          # open a file
hc *                # open every file here
hc file.py:20       # open at line 20
git diff | hc -     # read from a pipe
```

## First keys

| Key | What |
|---|---|
| Ctrl+P | Find file |
| Alt+F | Search in all files |
| Ctrl+S | Save, and go to Normal mode |
| Ctrl+K / Ctrl+U | Cut line / paste |
| Ctrl+D | Select next match too |
| Alt+P | All commands |
| Esc, Space | Menu: f files, e explorer, / search |
| Alt+H | Help |
| Ctrl+Q | Close tab. On the last one: quit |

All keys: [KEYBINDINGS.md](KEYBINDINGS.md). More help: [GUIDE.md](GUIDE.md). Your own code: [LUA.md](LUA.md).

## What it does

- Opens in Normal mode, press Esc or `i` to type (`start-in-insert = true` skips that). Typing replaces a selection, as nature intended.
- Colours for 40+ languages, built in.
- Many cursors, splits, tabs, mouse.
- Suggestions, errors, rename, format (with a language server).
- Go to definition and symbols work without a server too.
- Git: change bars, branch, undo one change.
- Saves files that need root. It asks for your password, not your patience.
- Lua: change any part you don't like.
- Works in any terminal, even the bare Linux console.
- Sleeps when you don't type.

## How light

Same machine, same files, next to Helix 25.07. The normal file is 85 KB of dense C, which Helix does not enjoy.
Without language servers: those eat what they eat, in any editor.

| | hyprcode | Helix |
|---|---|---|
| Start, normal file | 4 ms | 100 ms |
| Start, 18 MB of C | 27 ms | 582 ms |
| Memory, normal file | 1.2 MB | 24 MB |
| Memory, 18 MB of C | 25 MB | 118 MB |
| Memory, 128 MB log | 146 MB | 160 MB |
| Key to screen, normal file | 0.4 ms | 27 ms |
| Key to screen, 18 MB of C | 0.4 ms | 1.4 ms |
| CPU while idle | 0 | 0 |

Measure it yourself: `python3 tests/bench.py FILE WORD ./hyprcode helix`. Trust no README.

## Files

| File | What |
|---|---|
| `~/.config/hyprcode/config.toml` | Settings |
| `~/.config/hyprcode/init.lua` | Your own code |
| `~/.config/hyprcode/ignore` | Files to hide from search |
| `~/.local/state/hyprcode/` | Last positions, rescued files |
