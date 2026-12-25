# Lua

Don't like something? Change it. Esc, Space, L opens `~/.config/hyprcode/init.lua`.
Save, and it runs. A mistake shows in the status line with its line number. Judgement-free.

Needs Lua 5.4 or 5.5 on the system. No `init.lua`, no Lua loaded, no memory used.

```lua
hc.opt.relative_numbers = false
hc.color{ accent = "#d7729f" }

hc.map("all", "C-j", "join")                       -- a key for a command
hc.map("normal", "space j", function()             -- a key for your code
  hc.msg("line " .. hc.cursor())
end, "Where am I")

hc.command("date", function()                      -- :date, also in Alt+P
  hc.insert(os.date("%Y-%m-%d"))
end, "Insert the date")

hc.on("saved", function(path)                      -- restart waybar when you edit it
  if path:match("waybar") then hc.sh("pkill -SIGUSR2 waybar", function() end) end
end)

hc.status(function() return os.date("%H:%M") end)  -- your bit of the status line
```

Split it up: `require("mine")` loads `~/.config/hyprcode/lua/mine.lua`.

## Settings

| Call | What |
|---|---|
| `hc.opt.tab_width = 2` | Set. Read it the same way. All names: [config.toml](GUIDE.md#1-settings) |
| `hc.theme("nord")` | Theme |
| `hc.color{ bg = "#101010" }` | Colours: bg, fg, accent, red, green… |
| `hc.lang("python", { lsp = "ruff server", formatter = "ruff format -", files = "py wsgi" })` | Language server, formatter, file names |
| `hc.map(mode, keys, action, text)` | Key. Mode: all, insert, normal, select |
| `hc.command(name, fn, text)` | Command. Reuse a built-in name to replace it |
| `hc.run("save")` | Run any command |

## Text

Lines and columns start at 1. Line -1 is the last one.

| Call | What |
|---|---|
| `hc.text()`, `hc.set_text(s)` | Whole file |
| `hc.line(n)`, `hc.set_line(n, s)` | One line. `nil` means this line |
| `hc.lines()` | How many |
| `hc.selection()` | Selected text |
| `hc.insert(s)` | Type at every cursor, or replace the selections |
| `hc.word()` | Word under the cursor |
| `hc.cursor()` | Line, column |
| `hc.go(line, col)` | Move there |
| `hc.select(l1, c1, l2, c2)` | Select |

One run of your code is one undo.

## Files

| Call | What |
|---|---|
| `hc.path()`, `hc.language()`, `hc.modified()` | About this file |
| `hc.files()` | Open files |
| `hc.open(path, line)` | Open |
| `hc.cwd()` | Folder |
| `hc.mode()`, `hc.mode("normal")` | Read or set the mode |

## Screen

| Call | What |
|---|---|
| `hc.msg(text, kind)` | Message. Kind: info, ok, warn, error. `print` works too |
| `hc.popup(text)` | Box at the cursor, Markdown |
| `hc.status(fn)` | Text in the status line |
| `hc.input(label, default, fn)` | Ask for text |
| `hc.ask(question, fn)` | Yes or no |
| `hc.pick(title, items, fn)` | List with search. Your function gets the item and its number |

## System

| Call | What |
|---|---|
| `hc.sh(cmd, fn)` | Run beside you. Your function gets output, exit code, errors |
| `hc.sh(cmd, input)` | Run and wait. Gives back the output |
| `hc.term(cmd)` | Run on the full screen |
| `hc.clipboard(s)` | Copy |
| `hc.after(ms, fn)` | Later |

## Events

`hc.on(event, fn)`

| Event | When |
|---|---|
| start, quit | hyprcode starts or quits |
| open | A file is shown for the first time |
| save, saved | Before and after saving |
| change | Text changed |
| mode | Mode changed. Gets the name |
| key | Any key, like `"Ctrl+B"`. Return `true` to keep it for yourself |
| focus, blur | The window is entered or left. `blur` returning `true` skips auto-save |

Code that runs for far too long is stopped. The editor survives your `while true`.
