# Keys

Alt+H shows the short list. Alt+P finds any command and shows its key.

Every key here works in every terminal. A few extra ones are [at the end](#extra-keys).

## Space menu

Esc, then Space. The menu shows itself, so there is nothing to memorise. You're welcome.

| Key | What |
|---|---|
| Space f (or Space Space) | Find file |
| Space F | Find file in the git project |
| Space e | File explorer |
| Space / | Search in all files |
| Space b | Open files |
| Space o | Recent files |
| Space . | Last file |
| Space 1…9 | Go to tab |
| Space n / x / T / q | New / close / reopen / quit |
| Space W | Save as |
| Space s / S | Symbols here / in the project |
| Space d | Problems |
| Space k | Docs |
| Space r / a / l | Rename / quick fix / format |
| Space c | Comment |
| Space m | Select all matches |
| Space g | Changed files (git) |
| Space u | Undo the git change here |
| Space v | Split |
| Space w | More about splits |
| Space R | Run this file |
| Space Enter | Shell. `exit` comes back |
| Space t | Themes |
| Space , | Settings |
| Space L | Your Lua file |
| Space ? | All commands |

Normal mode doesn't edit, so there the editing ones stay out of the menu.
Alt+Space opens the same menu while you type, if your desktop hasn't claimed it.

## Files

| Key | What |
|---|---|
| Ctrl+P | Find file here |
| Alt+O | Find file in the git project |
| Alt+F | Search in all files |
| Ctrl+E | File explorer |
| Ctrl+O | Open files |
| Ctrl+R | Recent files |
| Ctrl+N | New file |
| Ctrl+S | Save, and go to Normal mode |
| Alt+S | Save as |
| Ctrl+← / → | Previous / next tab |
| Alt+1…9 | Go to tab |
| Ctrl+W | Close tab |
| Alt+T | Reopen tab |
| Ctrl+Q | Close the split or tab. On the last one: quit. Asks about unsaved changes |
| Ctrl+X | Cut. With nothing selected: quit |

## Edit

| Key | What |
|---|---|
| Ctrl+C / V | Copy / paste. With nothing selected: whole line |
| Ctrl+Z / Y | Undo / redo |
| Alt+C or Ctrl+/ | Comment |
| Tab / Shift+Tab | Indent / unindent |
| Alt+↑ / ↓ | Move line |
| Alt+Shift+↑ / ↓ | Copy line up / down |
| Alt+Backspace | Delete word |
| Alt+Enter | New line below |
| Alt+Shift+F | Format the file, or just the selection |

## From nano

| Key | What |
|---|---|
| Ctrl+K | Cut line. Press again to collect more |
| Ctrl+U | Paste them |
| Alt+U / E | Undo / redo |
| Alt+R | Replace |
| Alt+G | Go to line |
| Alt+\ / Alt+/ | File start / end |
| Alt+] | Matching bracket |
| Alt+X | Show the main keys at the bottom |

## Select

| Key | What |
|---|---|
| Shift+arrows | Select |
| Ctrl+L | Select line |
| Ctrl+A | Select all |
| Alt+Shift+→ / ← | Grow / shrink |
| Ctrl+D | Select word, then add the next match |
| Alt+L | Select all matches |
| Ctrl+Alt+↑ / ↓ | Add cursor above / below |
| Alt+click | Add cursor |

## Move

| Key | What |
|---|---|
| Alt+← / → | Word |
| Ctrl+↑ / ↓ | Block, or git change if one comes first |
| Ctrl+Home / End | File start / end |
| Ctrl+B | Matching bracket |
| Alt+, / . | Jump back / forward |
| Alt+J / K | Next / previous git change |

## Find

| Key | What |
|---|---|
| Ctrl+F | Find |
| ↓ or Enter / ↑ | Next / previous |
| Alt+R, or Tab in the bar | Replace |
| Alt+C / W / R | In the bar: match case / whole word / regex |
| Alt+A | In the bar: replace all |
| F3 | Next match |

## Code

| Key | What |
|---|---|
| Ctrl+Space | Suggestions |
| Tab | Take the suggestion |
| Alt+D | Docs |
| F12 or Ctrl+click | Go to definition |
| Shift+F12 | Find uses |
| F2 | Rename |
| Alt+A | Quick fix |
| F8 | Next problem |
| Ctrl+T | Symbols |
| F5 | Run this file |

## Splits

| Key | What |
|---|---|
| Ctrl+\ | Split |
| F6 | Next split |
| Alt+Enter (in a list) | Open in a split |

## Normal mode

Esc goes in. Esc or `i` goes out. It only looks, moves and copies, so your cat can walk on the keyboard.

| Key | What |
|---|---|
| h j k l, w b e, f t | Move |
| x, v, %, s | Select line, select mode, all, by pattern |
| m i, m a | Select inside / around |
| y | Copy |
| / n N | Find, next, previous |
| g | Go to… |
| Space | [Menu](#space-menu) |
| : | Command line |

`g`, `Space`, `m`, `z`, `[` and `]` show their next keys on screen.

Want `d`, `c`, `p`, `u` and the other Helix edit keys? Set `normal-readonly = false`.

## Extra keys

Newer terminals can send these too. If yours keeps them for itself, use the key on the right.

| Extra | Same as |
|---|---|
| Ctrl+Shift+P | Alt+P |
| Ctrl+Shift+G | Alt+F |
| Ctrl+Shift+O | Alt+O |
| Ctrl+Shift+S | Alt+S |
| Ctrl+Shift+T | Alt+T |
| Ctrl+Shift+L | Alt+L |
| Ctrl+Shift+F | Alt+Shift+F |
| Ctrl+Shift+Z | Ctrl+Y |
| Ctrl+Shift+D | Alt+Shift+↓ |
| Ctrl+Shift+K | Delete line, without copying it |
| Ctrl+Shift+← / → | Select word |
| Ctrl+Enter | Alt+Enter |
| Ctrl+H | Alt+R |
| Ctrl+. | Alt+A |
| Ctrl+, | Space , |
| Ctrl+` | Space Enter |
| F1 | Alt+H |
