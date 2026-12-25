// Languages and highlighting. Every lexer works one line at a time and hands a small state to the next
// line, so an edit only re-lexes from the changed line down to the bottom of the screen.
#include "hc.h"

enum { LX_NONE, LX_CODE, LX_HTML, LX_CSS, LX_MD, LX_CONF, LX_DIFF };
enum {
    F_HASH = 1,        // # comments
    F_SLASH = 2,       // // comments
    F_CBLOCK = 4,      // /* */
    F_TRIPLE = 8,      // """ strings
    F_CHAR = 16,       // ' is a character literal
    F_TPL = 32,        // `template ${x}`
    F_RAWTICK = 64,    // `raw`
    F_DOLLAR = 128,    // $var
    F_PRE = 256,       // #include
    F_AT = 512,        // @decorator
    F_NOCASE = 1024,   // case-insensitive keywords
    F_MLSTR = 2048,    // strings may span lines
    F_JSX = 4096,
    F_REGEX = 8192,    // /re/ literals
    F_DASH = 16384,    // -- comments
    F_LIFE = 32768,    // rust: 'a lifetimes, raw strings, #[attr], macros!
    F_LBRK = 65536,    // lua [[ ]]
    F_PHP = 1 << 17,   // file starts in HTML
    F_KEYSTR = 1 << 18,// "key": in JSON
    F_NOTYPE = 1 << 19,// don't colour Capitalised words as types
    F_XML = 1 << 20,
    F_SEMI = 1 << 21,  // ; comments
};

#define JS_KW "async await class const constructor debugger delete enum export extends function get import in instanceof let new of package set static super this typeof var void with yield as from satisfies"
#define TS_KW " abstract declare implements interface keyof is infer module namespace override private protected public readonly type unique asserts accessor"
#define JS_CTL "break case catch continue default do else finally for if return switch throw try while"
#define JS_CONST "true false null undefined NaN Infinity"
#define C_KW "auto const extern inline register restrict sizeof static struct typedef union enum volatile _Atomic _Alignas _Alignof _Bool _Generic _Noreturn _Static_assert _Thread_local typeof alignas alignof static_assert thread_local constexpr"
#define C_CTL "break case continue default do else for goto if return switch while"
#define C_TYPES "bool char double float int long short signed unsigned void size_t ssize_t ptrdiff_t intptr_t uintptr_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t off_t pid_t time_t FILE va_list wchar_t"
#define CFAM (F_SLASH | F_CBLOCK | F_CHAR)
#define VSC "sudo npm i -g vscode-langservers-extracted"

Lang LANGS[] = {
    {"text", "txt log", "LICENSE README", LX_NONE, 0, NULL, NULL, NULL, 0, 0, 0, 0, 4, NULL, NULL, NULL, NULL, 0},
    {"c", "c h", "", LX_CODE, CFAM | F_PRE | F_NOTYPE, "//", "/*", "*/", C_KW, C_CTL, C_TYPES, "NULL true false stdin stdout stderr errno", 4, "c", "clangd", "clang-format", "sudo pacman -S clang", 0},
    {"cpp", "cc cpp cxx hh hpp hxx ino inl", "", LX_CODE, CFAM | F_PRE, "//", "/*", "*/", C_KW " class concept consteval constinit const_cast decltype delete dynamic_cast explicit export final friend mutable namespace new noexcept operator override private protected public reinterpret_cast requires static_cast template this typeid typename using virtual", C_CTL " catch throw try co_await co_return co_yield", C_TYPES " string vector map set pair unique_ptr shared_ptr", "NULL nullptr true false", 4, "cpp", "clangd", "clang-format", "sudo pacman -S clang", 0},
    {"python", "py pyi pyw", "python python3 SConstruct wscript", LX_CODE, F_HASH | F_TRIPLE | F_AT, "#", NULL, NULL, "and as assert async await class def del from global import in is lambda nonlocal not or with self cls match type", "break case continue elif else except finally for if pass raise return try while yield", "int str float bool list dict set tuple bytes object complex frozenset range type", "True False None Ellipsis NotImplemented __name__ __file__", 4, "python", "basedpyright-langserver --stdio|pyright-langserver --stdio|pylsp|jedi-language-server|ruff server", "ruff format --quiet -|black -q -", "sudo pacman -S pyright", 0},
    {"javascript", "js mjs cjs jsx", "node deno bun", LX_CODE, F_SLASH | F_CBLOCK | F_TPL | F_JSX | F_REGEX | F_AT, "//", "/*", "*/", JS_KW, JS_CTL, "", JS_CONST, 2, "javascript", "typescript-language-server --stdio|vtsls --stdio|tsc --lsp --stdio", "prettier --stdin-filepath %", "sudo pacman -S typescript-language-server", 0},
    {"typescript", "ts mts cts", "", LX_CODE, F_SLASH | F_CBLOCK | F_TPL | F_REGEX | F_AT, "//", "/*", "*/", JS_KW TS_KW, JS_CTL, "any bigint boolean never number object string symbol unknown void", JS_CONST, 2, "typescript", "typescript-language-server --stdio|vtsls --stdio|tsc --lsp --stdio", "prettier --stdin-filepath %", "sudo pacman -S typescript-language-server", 0},
    {"tsx", "tsx", "", LX_CODE, F_SLASH | F_CBLOCK | F_TPL | F_JSX | F_REGEX | F_AT, "//", "/*", "*/", JS_KW TS_KW, JS_CTL, "any bigint boolean never number object string symbol unknown void", JS_CONST, 2, "typescriptreact", "typescript-language-server --stdio|vtsls --stdio|tsc --lsp --stdio", "prettier --stdin-filepath %", "sudo pacman -S typescript-language-server", 0},
    {"html", "html htm xhtml jinja j2 njk ejs hbs", "", LX_HTML, 0, NULL, "<!--", "-->", 0, 0, 0, 0, 2, "html", "vscode-html-language-server --stdio", "prettier --stdin-filepath %", VSC, 0},
    {"vue", "vue", "", LX_HTML, 0, NULL, "<!--", "-->", 0, 0, 0, 0, 2, "vue", "vue-language-server --stdio", "prettier --stdin-filepath %", "sudo npm i -g @vue/language-server", 0},
    {"svelte", "svelte astro", "", LX_HTML, 0, NULL, "<!--", "-->", 0, 0, 0, 0, 2, "svelte", "svelteserver --stdio", "prettier --stdin-filepath %", "sudo npm i -g svelte-language-server", 0},
    {"xml", "xml svg xsd xsl plist rss ui qrc csproj", "", LX_HTML, F_XML, NULL, "<!--", "-->", 0, 0, 0, 0, 2, "xml", "lemminx", "xmllint --format -", NULL, 0},
    {"php", "php phtml inc", "php", LX_HTML, F_PHP | F_SLASH | F_CBLOCK | F_HASH | F_DOLLAR | F_MLSTR, "//", "/*", "*/", "abstract and array as callable class clone const declare echo empty enum extends final fn function global implements include include_once instanceof insteadof interface isset list namespace new or print private protected public readonly require require_once static trait unset use var xor", "break case catch continue default die do else elseif endfor endforeach endif endswitch endwhile exit finally for foreach goto if match return switch throw try while yield", "bool float int iterable mixed never object string void self parent", "true false null TRUE FALSE NULL PHP_EOL __DIR__ __FILE__ __LINE__ __CLASS__", 4, "php", "intelephense --stdio|phpactor language-server", NULL, "sudo npm i -g intelephense", 0},
    {"css", "css", "", LX_CSS, F_CBLOCK, NULL, "/*", "*/", 0, 0, 0, 0, 2, "css", "vscode-css-language-server --stdio", "prettier --stdin-filepath %", VSC, 0},
    {"scss", "scss sass less", "", LX_CSS, F_CBLOCK | F_SLASH, "//", "/*", "*/", 0, 0, 0, 0, 2, "scss", "vscode-css-language-server --stdio", "prettier --stdin-filepath %", VSC, 0},
    {"json", "json jsonc json5 geojson webmanifest ipynb", ".prettierrc .eslintrc .babelrc", LX_CODE, F_SLASH | F_CBLOCK | F_KEYSTR, "//", "/*", "*/", "", "", "", "true false null", 2, "json", "vscode-json-language-server --stdio", "prettier --stdin-filepath %|jq .", VSC, 0},
    {"markdown", "md markdown mdx", "", LX_MD, 0, NULL, "<!--", "-->", 0, 0, 0, 0, 2, "markdown", "marksman server", "prettier --stdin-filepath %", "sudo pacman -S marksman", 0},
    {"bash", "sh bash zsh ksh PKGBUILD install ebuild", ".bashrc .bash_profile .bash_aliases .profile .zshrc .zprofile .zshenv PKGBUILD bash sh zsh dash ksh", LX_CODE, F_HASH | F_DOLLAR | F_MLSTR | F_NOTYPE, "#", NULL, NULL, "alias declare export function local readonly typeset unset source eval exec set shift trap", "break case continue do done elif else esac exit fi for if in return select then until while", "", "true false", 4, "shellscript", "bash-language-server start", "shfmt -", "sudo pacman -S bash-language-server", 0},
    {"fish", "fish", "fish", LX_CODE, F_HASH | F_DOLLAR | F_MLSTR | F_NOTYPE, "#", NULL, NULL, "function set alias source and or not", "begin break case continue else end for if in return switch while", "", "true false", 4, NULL, NULL, "fish_indent", NULL, 0},
    {"rust", "rs", "", LX_CODE, F_SLASH | F_CBLOCK | F_LIFE | F_MLSTR, "//", "/*", "*/", "as async await const crate dyn enum extern fn impl in let macro_rules mod move mut pub ref self static struct super trait type union unsafe use where", "break continue else for if loop match return while yield", "Self bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 usize", "true false None Some Ok Err", 4, "rust", "rust-analyzer", "rustfmt --emit stdout", "sudo pacman -S rust-analyzer", 0},
    {"go", "go", "", LX_CODE, CFAM | F_RAWTICK, "//", "/*", "*/", "chan const func import interface map package range struct type var", "break case continue default defer else fallthrough for go goto if return select switch", "any bool byte comparable complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 uint32 uint64 uintptr", "true false nil iota", -4, "go", "gopls", "gofmt", "sudo pacman -S gopls", 0},
    {"java", "java", "", LX_CODE, CFAM | F_AT | F_TRIPLE, "//", "/*", "*/", "abstract assert class enum extends final implements import instanceof interface native new package private protected public record sealed permits static strictfp super synchronized this throws transient var volatile non-sealed", "break case catch continue default do else finally for if return switch throw try while yield", "boolean byte char double float int long short void", "true false null", 4, "java", "jdtls", "google-java-format -", "yay -S jdtls", 0},
    {"kotlin", "kt kts", "", LX_CODE, CFAM | F_AT | F_TRIPLE, "//", "/*", "*/", "abstract as by class companion const constructor data enum external final fun import in infix init inline inner interface internal is lateinit object open operator out override package private protected public reified sealed super suspend this typealias val var vararg where", "break catch continue do else finally for if return throw try when while", "", "true false null", 4, "kotlin", "kotlin-language-server", "ktlint --stdin -F", NULL, 0},
    {"csharp", "cs", "", LX_CODE, CFAM, "//", "/*", "*/", "abstract as async await base checked class const delegate enum event explicit extern fixed get implicit in init interface internal is lock namespace new operator out override params partial private protected public readonly record ref required sealed set sizeof stackalloc static struct this typeof unchecked unsafe using value virtual volatile when where", "break case catch continue default do else finally for foreach goto if return switch throw try while yield", "bool byte char decimal double dynamic float int long nint object sbyte short string uint ulong ushort var void", "true false null", 4, "csharp", "csharp-ls|OmniSharp -lsp", NULL, NULL, 0},
    {"swift", "swift", "", LX_CODE, F_SLASH | F_CBLOCK | F_TRIPLE | F_AT, "//", "/*", "*/", "actor as associatedtype async await class deinit enum extension fileprivate final func import in init inout internal is lazy let mutating open operator override private protocol public rethrows self some static struct subscript super throws typealias var weak where", "break case catch continue default defer do else fallthrough for guard if repeat return switch throw try while", "", "true false nil", 4, "swift", "sourcekit-lsp", "swift-format", NULL, 0},
    {"dart", "dart", "", LX_CODE, F_SLASH | F_CBLOCK | F_TRIPLE | F_AT, "//", "/*", "*/", "abstract as async await class const covariant enum export extends extension external factory final get implements import in interface is late library mixin new on operator part required sealed set static super this typedef var with", "break case catch continue default do else finally for if rethrow return switch throw try while yield", "bool double dynamic int num void", "true false null", 2, "dart", "dart language-server", "dart format -o show", NULL, 0},
    {"zig", "zig zon", "", LX_CODE, F_SLASH | F_CHAR | F_AT, "//", NULL, NULL, "align allowzero and anyframe anytype asm async await callconv comptime const enum error export extern fn inline linksection noalias noinline nosuspend opaque or packed pub struct test threadlocal union usingnamespace var volatile", "break catch continue defer else errdefer for if orelse resume return suspend switch try unreachable while", "bool f16 f32 f64 i8 i16 i32 i64 i128 isize type u8 u16 u32 u64 u128 usize void anyerror noreturn", "true false null undefined", 4, "zig", "zls", "zig fmt --stdin", "sudo pacman -S zls", 0},
    {"lua", "lua", "lua luajit", LX_CODE, F_DASH | F_LBRK, "--", "--[[", "]]", "and function in local not or", "break do else elseif end for goto if repeat return then until while", "", "true false nil self", 4, "lua", "lua-language-server", "stylua -", "sudo pacman -S lua-language-server", 0},
    {"ruby", "rb rake gemspec", "Gemfile Rakefile Vagrantfile ruby", LX_CODE, F_HASH | F_AT | F_MLSTR, "#", NULL, NULL, "alias and attr_accessor attr_reader attr_writer class def defined? extend include module not or private protected public require require_relative super undef", "begin break case do else elsif end ensure for if in loop next raise redo rescue retry return then unless until when while yield", "", "true false nil self", 2, "ruby", "ruby-lsp|solargraph stdio", "rubocop -A --stdin %", NULL, 0},
    {"elixir", "ex exs", "elixir", LX_CODE, F_HASH | F_TRIPLE | F_AT, "#", NULL, NULL, "alias and def defimpl defmacro defmodule defp defprotocol defstruct fn import in not or quote require unquote use when", "after case catch cond do else end for if raise receive rescue throw try unless with", "", "true false nil", 2, "elixir", "elixir-ls", "mix format -", NULL, 0},
    {"haskell", "hs", "", LX_CODE, F_DASH, "--", "{-", "-}", "as class data deriving family forall foreign hiding import infix infixl infixr instance module newtype qualified type where", "case do else if in let of then", "", "True False Nothing Just", 2, "haskell", "haskell-language-server-wrapper --lsp", "ormolu", NULL, 0},
    {"sql", "sql", "", LX_CODE, F_DASH | F_CBLOCK | F_NOCASE | F_NOTYPE | F_MLSTR, "--", "/*", "*/", "add all alter and any as asc begin between by cascade check column commit constraint create cross database default delete desc distinct drop exists explain foreign from full function grant group having if in index inner insert into is join key left like limit not offset on or order outer primary procedure references replace returning revoke right rollback select set table then to transaction trigger truncate union unique update using values view where with", "case else end when", "bigint bit blob boolean char date datetime decimal double float int integer json jsonb numeric real serial smallint text time timestamp uuid varchar", "true false null", 4, "sql", "sqls", NULL, NULL, 0},
    {"glsl", "glsl vert frag comp wgsl hlsl", "", LX_CODE, CFAM | F_PRE, "//", "/*", "*/", "attribute const in inout layout out precision struct uniform varying highp mediump lowp fn let var", "break case continue default discard do else for if return switch while", "bool float int uint void vec2 vec3 vec4 mat2 mat3 mat4 sampler2D samplerCube", "true false", 4, NULL, NULL, NULL, NULL, 0},
    {"nix", "nix", "", LX_CODE, F_HASH | F_CBLOCK | F_MLSTR, "#", "/*", "*/", "assert import in inherit let or rec with", "else if then", "", "true false null", 2, "nix", "nil|nixd", "nixfmt", NULL, 0},
    {"qml", "qml", "", LX_CODE, F_SLASH | F_CBLOCK | F_TPL, "//", "/*", "*/", JS_KW " property signal readonly alias required component", JS_CTL, "bool double int list real string url var color", JS_CONST, 4, "qml", "qmlls|qmlls6", "qmlformat", "sudo pacman -S qt6-declarative", 0},
    {"make", "mk mak", "Makefile makefile GNUmakefile", LX_CODE, F_HASH | F_DOLLAR | F_NOTYPE, "#", NULL, NULL, "define endef export include override private undefine unexport vpath", "else endif ifdef ifeq ifndef ifneq", "", "", -4, NULL, NULL, NULL, NULL, 0},
    {"cmake", "cmake", "CMakeLists.txt", LX_CODE, F_HASH | F_NOCASE | F_NOTYPE, "#", NULL, NULL, "function macro set option project add_executable add_library target_link_libraries find_package include", "else elseif endforeach endfunction endif endmacro endwhile foreach if return while", "", "on off true false", 2, "cmake", "cmake-language-server", NULL, NULL, 0},
    {"docker", "dockerfile", "Dockerfile Containerfile", LX_CODE, F_HASH | F_DOLLAR | F_NOTYPE, "#", NULL, NULL, "ADD ARG AS CMD COPY ENTRYPOINT ENV EXPOSE FROM HEALTHCHECK LABEL ONBUILD RUN SHELL STOPSIGNAL USER VOLUME WORKDIR", "", "", "", 4, "dockerfile", "docker-langserver --stdio", NULL, NULL, 0},
    {"vim", "vim", ".vimrc", LX_CODE, F_NOTYPE, "\"", NULL, NULL, "let set map nmap imap vmap nnoremap inoremap vnoremap autocmd augroup command function call source syntax", "if else elseif endif for endfor while endwhile return endfunction try catch endtry", "", "", 2, NULL, NULL, NULL, NULL, 0},
    {"lisp", "el lisp cl scm clj cljs", "", LX_CODE, F_SEMI | F_MLSTR | F_NOTYPE, ";", NULL, NULL, "defun defvar defmacro define lambda let let* setq defn def ns require use-package", "if cond when unless do loop progn begin", "", "nil t", 2, "clojure", NULL, NULL, NULL, 0},
    {"yaml", "yml yaml", ".clang-format .clangd", LX_CONF, F_HASH, "#", NULL, NULL, 0, 0, 0, 0, 2, "yaml", "yaml-language-server --stdio", "prettier --stdin-filepath %", "sudo pacman -S yaml-language-server", 0},
    {"toml", "toml", "Pipfile", LX_CONF, F_HASH, "#", NULL, NULL, 0, 0, 0, 0, 2, "toml", "taplo lsp stdio", "taplo format -", "sudo pacman -S taplo-cli", 0},
    {"conf", "conf ini cfg env desktop service timer socket mount automount path slice target network netdev link nspawn preset properties rules hook list gitconfig editorconfig SRCINFO", "fstab crypttab hosts sudoers locale.gen mirrorlist environment exports crontab .SRCINFO .env .gitignore .gitconfig .editorconfig .npmrc ignore config .gitmodules", LX_CONF, F_HASH | F_SEMI, "#", NULL, NULL, 0, 0, 0, 0, 4, NULL, NULL, NULL, NULL, 0},
    {"diff", "diff patch rej", "COMMIT_EDITMSG", LX_DIFF, F_HASH, "#", NULL, NULL, 0, 0, 0, 0, 4, NULL, NULL, NULL, NULL, 0},
};
const int NLANGS = LEN(LANGS);

static bool inlist(const char *list, const char *w, int n) {
    for (const char *s = list; s && *s;) {
        const char *e = strchrnul(s, ' ');
        if (e - s == n && !strncasecmp(s, w, (size_t)n)) return true;
        s = *e ? e + 1 : e;
    }
    return false;
}
Lang *lang_named(const char *w, int n) {
    for (int i = 0; i < NLANGS && n; i++) if ((int)strlen(LANGS[i].name) == n && !strncasecmp(LANGS[i].name, w, (size_t)n)) return &LANGS[i];
    for (int i = 0; i < NLANGS && n; i++) if (inlist(LANGS[i].exts, w, n)) return &LANGS[i];
    if (n == 5 && !strncasecmp(w, "shell", 5)) return lang_named("bash", 4);
    return NULL;
}
Lang *lang_for(const char *path, const char *head, size_t n) {
    if (path) {
        const char *b = base_name(path), *dot = strrchr(b, '.');
        const char *ft = lua_filetype(b); if (ft) for (int i = 0; i < NLANGS; i++) if (!strcmp(LANGS[i].name, ft)) return &LANGS[i];
        for (int i = 1; i < NLANGS; i++) if (inlist(LANGS[i].files, b, (int)strlen(b))) return &LANGS[i];
        if (!strncmp(b, "Dockerfile", 10)) return lang_named("docker", 6);
        if (!strncmp(b, ".env", 4)) return lang_named("conf", 4);
        if (dot && dot[1]) for (int i = 0; i < NLANGS; i++) if (inlist(LANGS[i].exts, dot + 1, (int)strlen(dot + 1))) return &LANGS[i];
    }
    if (n > 2 && head[0] == '#' && head[1] == '!') {
        const char *e = memchr(head, '\n', n); if (!e) e = head + n;
        const char *s = head + 2;
        for (;;) {                                  // last path part, skipping "env" and flags
            while (s < e && *s == ' ') s++;
            const char *w = s;
            while (s < e && *s != ' ') { if (*s == '/') w = s + 1; s++; }
            int k = (int)(s - w);
            if (k <= 0) break;
            if ((k == 3 && !strncmp(w, "env", 3)) || *w == '-') continue;
            while (k > 1 && (isdigit((unsigned char)w[k - 1]) || w[k - 1] == '.')) k--;
            for (int i = 1; i < NLANGS; i++) if (inlist(LANGS[i].files, w, k)) return &LANGS[i];
            break;
        }
    }
    if (n > 5 && !strncmp(head, "<?xml", 5)) return lang_named("xml", 3);
    return &LANGS[0];
}

// ── keyword table ──
typedef struct { const char *w; uint8_t n, t; } KwE;
enum { KWN = 1024 };
static unsigned kwhash(const char *s, int n, bool fold) {
    unsigned h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ (unsigned char)(fold ? tolower((unsigned char)s[i]) : s[i])) * 16777619u;
    return h ^ h >> 13;
}
static void kwadd(Lang *l, const char *list, Tok t) {
    KwE *tab = l->kwtab;
    bool fold = l->flags & F_NOCASE;
    for (const char *s = list; s && *s;) {
        const char *e = strchrnul(s, ' ');
        int n = (int)(e - s);
        if (n) {
            unsigned i = kwhash(s, n, fold) % KWN;
            while (tab[i].w && !(tab[i].n == n && !strncmp(tab[i].w, s, (size_t)n))) i = (i + 1) % KWN;
            if (!tab[i].w) tab[i] = (KwE){s, (uint8_t)n, (uint8_t)t};
        }
        s = *e ? e + 1 : e;
    }
}
static Tok kwfind(Lang *l, const char *s, int n) {
    if (!l->kwtab) {
        l->kwtab = xcalloc(KWN, sizeof(KwE));
        kwadd(l, l->ctl, T_CONTROL); kwadd(l, l->consts, T_CONST); kwadd(l, l->types, T_TYPE); kwadd(l, l->kw, T_KEYWORD);
    }
    if (n > 30) return T_NONE;
    KwE *tab = l->kwtab;
    bool fold = l->flags & F_NOCASE;
    for (unsigned i = kwhash(s, n, fold) % KWN; tab[i].w; i = (i + 1) % KWN)
        if (tab[i].n == n && !(fold ? strncasecmp(tab[i].w, s, (size_t)n) : strncmp(tab[i].w, s, (size_t)n))) return tab[i].t;
    return T_NONE;
}

// ── code lexer ──
// state: bits 0-7 mode, 8-15 argument, 16-63 a stack of 3-bit frames for JS templates and JSX
enum { M_CODE, M_BLOCK, M_STR, M_TRIPLE, M_RAW, M_LSTR, M_LCOM };
enum { FR_NONE, FR_BRACE, FR_TPL, FR_JTAG, FR_JKID };
#define FTOP(st) ((int)((st) >> 16 & 7))
#define FPUSH(st, f) ((st) = ((st) & 0xFFFF) | ((((st) >> 16) << 3 | (uint64_t)(f)) << 16))
#define FPOP(st) ((st) = ((st) & 0xFFFF) | (((st) >> 19) << 16))
#define SETM(st, m, a) ((st) = ((st) & ~(uint64_t)0xFFFF) | (uint64_t)(m) | (uint64_t)(uint8_t)(a) << 8)
static inline void mk(uint8_t *o, int a, int b, Tok t) { if (b > a) memset(o + a, t, (size_t)(b - a)); }
static inline bool has(const char *s, int n, int i, const char *z) { int k = (int)strlen(z); return i + k <= n && !memcmp(s + i, z, (size_t)k); }
static int findz(const char *s, int n, int i, const char *z) {
    const char *p = i < n ? memmem(s + i, (size_t)(n - i), z, strlen(z)) : NULL;
    return p ? (int)(p - s) : -1;
}

// scans string contents from i; returns the index after the closing quote or n (then *open = true)
static int lx_string(Lang *l, const char *s, int n, int i, char q, bool triple, uint8_t *o, bool *open) {
    *open = false;
    bool esc = !(q == '\'' && (l->flags & F_DOLLAR) && !strcmp(l->name, "bash"));
    while (i < n) {
        char c = s[i];
        if (c == '\\' && esc && i + 1 < n) { mk(o, i, i + 2, T_ESCAPE); i += 2; continue; }
        if (c == '\\' && esc && i + 1 == n) { o[i] = T_ESCAPE; *open = true; return n; }
        if (c == q && (!triple || (i + 2 < n && s[i + 1] == q && s[i + 2] == q))) { int k = triple ? 3 : 1; mk(o, i, i + k, T_STRING); return i + k; }
        if (c == '$' && (l->flags & F_DOLLAR) && q == '"' && i + 1 < n && (isword((unsigned char)s[i + 1]) || s[i + 1] == '{')) {
            int j = i + 1;
            if (s[j] == '{') { while (j < n && s[j] != '}' && s[j] != q) j++; if (j < n && s[j] == '}') j++; }
            else while (j < n && isword((unsigned char)s[j])) j++;
            mk(o, i, j, T_VAR); i = j; continue;
        }
        o[i++] = T_STRING;
    }
    *open = true;
    return n;
}
static int lx_number(const char *s, int n, int i, uint8_t *o) {
    int j = i + 1;
    while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_' || (s[j] == '.' && j + 1 < n && s[j + 1] != '.' && !isalpha((unsigned char)s[j + 1]))
                     || ((s[j] == '+' || s[j] == '-') && (s[j - 1] | 32) == 'e' && !(i + 1 < n && (s[i + 1] | 32) == 'x')))) j++;
    mk(o, i, j, T_NUMBER);
    return j;
}
static bool id0(char c) { return isalpha((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80; }

static void lx_code(Lang *l, const char *s, int n, uint64_t *sp, uint8_t *o) {
    uint64_t st = *sp;
    unsigned f = l->flags;
    int i = 0;
    char prev = 0;                                  // last significant char; 'a' after a value, 0 at line start
    bool dot = false;
    if ((f & F_PRE) && (st & 0xFF) == M_CODE) {
        int j = 0;
        while (j < n && isspace((unsigned char)s[j])) j++;
        if (j < n && s[j] == '#') {
            int k = j + 1;
            while (k < n && isspace((unsigned char)s[k])) k++;
            int w = k;
            while (k < n && isalpha((unsigned char)s[k])) k++;
            mk(o, j, k, T_PREPROC);
            if (has(s, n, w, "include")) {
                int a = k; while (a < n && isspace((unsigned char)s[a])) a++;
                if (a < n && s[a] == '<') { int e = findz(s, n, a, ">"); k = e < 0 ? n : e + 1; mk(o, a, k, T_STRING); }
            }
            i = k;
        }
    }
    while (i < n) {
        int mode = (int)(st & 0xFF), arg = (int)(st >> 8 & 0xFF);
        if (mode == M_BLOCK) {
            int e = findz(s, n, i, l->bc);
            int k = e < 0 ? n : e + (int)strlen(l->bc);
            mk(o, i, k, T_COMMENT); i = k;
            if (e >= 0) SETM(st, M_CODE, 0);
            continue;
        }
        if (mode == M_STR || mode == M_TRIPLE) {
            bool open;
            i = lx_string(l, s, n, i, (char)arg, mode == M_TRIPLE, o, &open);
            if (!open) { SETM(st, M_CODE, 0); prev = 'a'; }
            continue;
        }
        if (mode == M_RAW) {                        // arg 255: `raw`, else rust r##" with arg hashes
            int e = i;
            for (; e < n; e++) {
                if (arg == 255) { if (s[e] == '`') { e++; break; } continue; }
                if (s[e] == '"') { int h = 0; while (h < arg && e + 1 + h < n && s[e + 1 + h] == '#') h++; if (h == arg) { e += 1 + h; break; } }
            }
            bool closed = e <= n && e > i && (arg == 255 ? s[e - 1] == '`' : s[e - 1] == (arg ? '#' : '"'));
            mk(o, i, e, T_STRING); i = e;
            if (closed) { SETM(st, M_CODE, 0); prev = 'a'; }
            continue;
        }
        if (mode == M_LSTR || mode == M_LCOM) {
            int e = findz(s, n, i, "]]"), k = e < 0 ? n : e + 2;
            mk(o, i, k, mode == M_LCOM ? T_COMMENT : T_STRING); i = k;
            if (e >= 0) SETM(st, M_CODE, 0);
            continue;
        }
        int fr = FTOP(st);
        if (fr == FR_TPL) {
            if (s[i] == '\\') { mk(o, i, MIN(n, i + 2), T_ESCAPE); i += 2; }
            else if (s[i] == '`') { o[i++] = T_STRING; FPOP(st); prev = 'a'; }
            else if (s[i] == '$' && i + 1 < n && s[i + 1] == '{') { mk(o, i, i + 2, T_ESCAPE); i += 2; FPUSH(st, FR_BRACE); prev = 0; }
            else o[i++] = T_STRING;
            continue;
        }
        if (fr == FR_JKID) {
            if (s[i] == '{') { o[i++] = T_PUNCT; FPUSH(st, FR_BRACE); prev = 0; }
            else if (s[i] == '<' && i + 1 < n && s[i + 1] == '/') {
                int e = findz(s, n, i, ">"), k = e < 0 ? n : e + 1;
                mk(o, i, k, T_TAG); o[i] = o[i + 1] = T_PUNCT; if (e >= 0) o[e] = T_PUNCT;
                i = k; FPOP(st); prev = 'a';
            } else if (s[i] == '<') {
                o[i++] = T_PUNCT;
                if (i < n && s[i] == '>') { o[i++] = T_PUNCT; FPUSH(st, FR_JKID); }
                else { int k = i; while (k < n && (isalnum((unsigned char)s[k]) || strchr("_-.:", s[k]))) k++; mk(o, i, k, T_TAG); if (k > i) FPUSH(st, FR_JTAG); i = k; }
            } else o[i++] = T_NONE;
            continue;
        }
        if (fr == FR_JTAG) {
            char c = s[i];
            if (c == '{') { o[i++] = T_PUNCT; FPUSH(st, FR_BRACE); prev = 0; }
            else if (c == '/' && i + 1 < n && s[i + 1] == '>') { mk(o, i, i + 2, T_PUNCT); i += 2; FPOP(st); prev = 'a'; }
            else if (c == '>') { o[i++] = T_PUNCT; FPOP(st); FPUSH(st, FR_JKID); }
            else if (c == '"' || c == '\'') { int e = i + 1; while (e < n && s[e] != c) e++; e = MIN(n, e + 1); mk(o, i, e, T_STRING); i = e; }
            else if (id0(c)) { int k = i; while (k < n && (isword((unsigned char)s[k]) || s[k] == '-' || s[k] == ':')) k++; mk(o, i, k, T_ATTR); i = k; }
            else { o[i] = isspace((unsigned char)c) ? T_NONE : T_OPER; i++; }
            continue;
        }
        char c = s[i], d = i + 1 < n ? s[i + 1] : 0;
        if (isspace((unsigned char)c)) { o[i++] = T_NONE; continue; }
        // comments
        if (((f & F_SLASH) && c == '/' && d == '/') || ((f & F_HASH) && c == '#' && !((f & F_PHP) && d == '[') && (!(f & F_DOLLAR) || i == 0 || isspace((unsigned char)s[i - 1]) || s[i - 1] == ';' || (f & F_PHP)))
            || ((f & F_SEMI) && c == ';') || ((f & F_DASH) && c == '-' && d == '-')) {
            if ((f & F_LBRK) && has(s, n, i, "--[[")) { SETM(st, M_LCOM, 0); continue; }
            mk(o, i, n, T_COMMENT); i = n; continue;
        }
        if (l->bo && l->bo[0] == c && !(f & F_LBRK) && has(s, n, i, l->bo)) {
            int k = (int)strlen(l->bo);
            mk(o, i, i + k, T_COMMENT); i += k; SETM(st, M_BLOCK, 0); continue;
        }
        if ((f & F_LBRK) && c == '[' && d == '[') { SETM(st, M_LSTR, 0); continue; }
        // rust specials
        if (f & F_LIFE) {
            if (c == '\'' && id0(d) && !(i + 2 < n && s[i + 2] == '\'')) { int k = i + 1; while (k < n && isword((unsigned char)s[k])) k++; if (!(k < n && s[k] == '\'')) { mk(o, i, k, T_ATTR); i = k; prev = 'a'; continue; } }
            if (c == '#' && (d == '[' || d == '!')) { int e = findz(s, n, i, "]"), k = e < 0 ? n : e + 1; mk(o, i, k, T_PREPROC); i = k; continue; }
            if (c == 'r' && (d == '"' || d == '#') && !(i && isword((unsigned char)s[i - 1]))) {
                int h = 0; while (i + 1 + h < n && s[i + 1 + h] == '#') h++;
                if (i + 1 + h < n && s[i + 1 + h] == '"') { mk(o, i, i + 2 + h, T_STRING); i += 2 + h; SETM(st, M_RAW, h); continue; }
            }
        }
        // strings
        if (c == '"' || c == '\'' ) {
            if (c == '\'' && (f & (F_CHAR | F_LIFE)) && !(f & F_TRIPLE && d == '\'')) {
                bool open; o[i] = T_STRING;
                int e = lx_string(l, s, n, i + 1, c, false, o, &open);
                if (open && e - i > 12) { o[i++] = T_PUNCT; continue; }   // stray apostrophe
                i = e; prev = 'a'; continue;
            }
            bool tri = (f & F_TRIPLE) && d == c && i + 2 < n && s[i + 2] == c, open;
            int k = tri ? 3 : 1, b = i;
            mk(o, i, i + k, T_STRING);
            i = lx_string(l, s, n, i + k, c, tri, o, &open);
            if (open && (tri || (f & F_MLSTR) || (n && s[n - 1] == '\\'))) SETM(st, tri ? M_TRIPLE : M_STR, c);
            if (!open && (f & F_KEYSTR)) { int j = i; while (j < n && isspace((unsigned char)s[j])) j++; if (j < n && s[j] == ':') mk(o, b, i, T_FIELD); }
            prev = 'a'; continue;
        }
        if (c == '`' && (f & F_TPL)) { o[i++] = T_STRING; FPUSH(st, FR_TPL); continue; }
        if (c == '`' && (f & F_RAWTICK)) { o[i++] = T_STRING; SETM(st, M_RAW, 255); continue; }
        if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)d) && prev != 'a')) { i = lx_number(s, n, i, o); prev = 'a'; dot = false; continue; }
        if (c == '$' && (f & F_DOLLAR)) {
            int k = i + 1;
            if (k < n && (s[k] == '{' || s[k] == '(') && !(f & F_PHP)) {
                if (s[k] == '(') { mk(o, i, i + 2, T_PUNCT); i += 2; prev = 0; continue; }
                while (k < n && s[k] != '}') k++;
                k = MIN(n, k + 1);
            } else if (k < n && strchr("@?#*!-$<^", s[k]) && !(f & F_PHP)) k++;
            else while (k < n && isword((unsigned char)s[k])) k++;
            mk(o, i, k, T_VAR); i = k; prev = 'a'; continue;
        }
        if (c == '@' && (f & F_AT) && (id0(d))) { int k = i + 1; while (k < n && (isword((unsigned char)s[k]) || s[k] == '.')) k++; mk(o, i, k, T_ATTR); i = k; prev = 0; continue; }
        // identifiers
        if (id0(c) || c == '$') {
            int k = i + 1;
            while (k < n && (isword((unsigned char)s[k]) || (s[k] == '$' && (f & F_TPL)))) k++;
            if ((f & F_TRIPLE) && k < n && k - i <= 2 && (s[k] == '"' || s[k] == '\'') && strspn(s + i, "fFrRbBuU") >= (size_t)(k - i)) { mk(o, i, k, T_STRING); i = k; continue; }
            Tok t = dot ? T_NONE : kwfind(l, s + i, k - i);
            int j = k; while (j < n && s[j] == ' ') j++;
            bool ctl = t == T_CONTROL || t == T_KEYWORD;
            if (t == T_NONE) {
                bool upper = isupper((unsigned char)c), allup = upper;
                for (int m = i; m < k && allup; m++) if (islower((unsigned char)s[m])) allup = false;
                if (j < n && s[j] == '(' && !(f & F_NOTYPE && j > k && (f & F_DOLLAR))) t = T_FUNC;
                else if ((f & F_LIFE) && k < n && s[k] == '!' && !(k + 1 < n && s[k + 1] == '=')) { t = T_FUNC; k++; }
                else if (dot) t = T_FIELD;
                else if (allup && k - i > 1) t = T_CONST;
                else if (upper && !(f & F_NOTYPE)) t = T_TYPE;
                else if ((f & F_NOTYPE) && k - i > 2 && s[k - 1] == 't' && s[k - 2] == '_') t = T_TYPE;
            }
            mk(o, i, k, t); i = k;
            prev = ctl ? 0 : 'a'; dot = false; continue;
        }
        // regex literals and JSX
        if (c == '/' && (f & F_REGEX) && prev != 'a' && prev != ')' && prev != ']' && prev != '}') {
            int k = i + 1; bool cls = false, ok = false;
            for (; k < n; k++) { if (s[k] == '\\') { k++; continue; } if (s[k] == '[') cls = true; else if (s[k] == ']') cls = false; else if (s[k] == '/' && !cls) { ok = true; break; } }
            if (ok) { k++; while (k < n && isalpha((unsigned char)s[k])) k++; mk(o, i, k, T_ESCAPE); i = k; prev = 'a'; continue; }
        }
        if (c == '<' && (f & F_JSX) && prev != 'a' && prev != ')' && prev != ']' && (id0(d) || d == '>')) {
            o[i++] = T_PUNCT;
            if (d == '>') { o[i++] = T_PUNCT; FPUSH(st, FR_JKID); continue; }
            int k = i; while (k < n && (isalnum((unsigned char)s[k]) || strchr("_-.:", s[k]))) k++;
            mk(o, i, k, T_TAG); i = k; FPUSH(st, FR_JTAG); continue;
        }
        if (f & (F_TPL | F_JSX)) { if (c == '{') FPUSH(st, FR_BRACE); else if (c == '}' && fr == FR_BRACE) { FPOP(st); if (FTOP(st) == FR_TPL) { o[i++] = T_ESCAPE; continue; } } }
        o[i] = strchr("(){}[];,:.", c) ? T_PUNCT : T_OPER;
        dot = (c == '.' && d != '.' && !(i && s[i - 1] == '.')) || (c == '>' && i && s[i - 1] == '-') || (c == ':' && (f & F_PHP) && i && s[i - 1] == ':');
        prev = c; i++;
    }
    if ((st & 0xFF) == M_STR && !(f & F_MLSTR) && !(n && s[n - 1] == '\\')) SETM(st, M_CODE, 0);
    *sp = st;
}

// ── CSS ── state: mode (1 comment), arg = brace depth
static void lx_css(Lang *l, const char *s, int n, uint64_t *sp, uint8_t *o) {
    int mode = (int)(*sp & 0xFF), depth = (int)(*sp >> 8 & 0xFF), i = 0;
    bool val = false;
    while (i < n) {
        if (mode == 1) { int e = findz(s, n, i, "*/"), k = e < 0 ? n : e + 2; mk(o, i, k, T_COMMENT); i = k; if (e >= 0) mode = 0; continue; }
        char c = s[i], d = i + 1 < n ? s[i + 1] : 0;
        if (c == '/' && d == '*') { mode = 1; continue; }
        if (c == '/' && d == '/' && (l->flags & F_SLASH)) { mk(o, i, n, T_COMMENT); break; }
        if (c == '"' || c == '\'') { int e = i + 1; while (e < n && s[e] != c) e += s[e] == '\\' ? 2 : 1; e = MIN(n, e + 1); mk(o, i, e, T_STRING); i = e; continue; }
        if (c == '{') { if (depth < 255) depth++; val = false; o[i++] = T_PUNCT; continue; }
        if (c == '}') { if (depth) depth--; val = false; o[i++] = T_PUNCT; continue; }
        if (c == ';') { val = false; o[i++] = T_PUNCT; continue; }
        if (c == '@') { int k = i + 1; while (k < n && (isalnum((unsigned char)s[k]) || s[k] == '-')) k++; mk(o, i, k, T_CONTROL); i = k; val = true; continue; }
        if (c == '$' || (c == '-' && d == '-')) { int k = i + 1; while (k < n && (isalnum((unsigned char)s[k]) || s[k] == '-' || s[k] == '_')) k++; mk(o, i, k, T_VAR); i = k; continue; }
        if (c == '#' && val && isxdigit((unsigned char)d)) { int k = i + 1; while (k < n && isxdigit((unsigned char)s[k])) k++; mk(o, i, k, T_NUMBER); i = k; continue; }
        if ((c == '.' || c == '#') && !val && (isalpha((unsigned char)d) || d == '_' || d == '-')) { int k = i + 1; while (k < n && (isword((unsigned char)s[k]) || s[k] == '-')) k++; mk(o, i, k, c == '.' ? T_TYPE : T_FUNC); i = k; continue; }
        if (isdigit((unsigned char)c) || ((c == '.' || c == '-') && isdigit((unsigned char)d))) { int k = i + 1; while (k < n && (isalnum((unsigned char)s[k]) || s[k] == '.' || s[k] == '%')) k++; mk(o, i, k, T_NUMBER); i = k; continue; }
        if (isalpha((unsigned char)c) || c == '-') {
            int k = i + 1; while (k < n && (isalnum((unsigned char)s[k]) || s[k] == '-' || s[k] == '_')) k++;
            int j = k; while (j < n && s[j] == ' ') j++;
            bool prop = depth && !val && j < n && s[j] == ':' && findz(s, n, j, "{") < 0;
            mk(o, i, k, prop ? T_FIELD : k < n && s[k] == '(' ? T_FUNC : val ? T_CONST : T_TAG);
            if (prop) { mk(o, k, j, T_NONE); o[j] = T_PUNCT; k = j + 1; val = true; }
            i = k; continue;
        }
        if (c == ':' && depth && !val && findz(s, n, i, "{") < 0) val = true;
        o[i] = isspace((unsigned char)c) ? T_NONE : c == '!' || c == '&' ? T_KEYWORD : T_PUNCT; i++;
    }
    *sp = (uint64_t)mode | (uint64_t)depth << 8;
}

// ── HTML, PHP, XML ── out: bits 0-3 mode, 4 in script tag, 5 in style tag
enum { H_TEXT, H_COM, H_TAG, H_JS, H_CSS, H_PHP, H_STR1, H_STR2 };
static Lang *sub(const char *n) { return lang_named(n, (int)strlen(n)); }
static int casefind(const char *s, int n, int i, const char *z) {
    int k = (int)strlen(z);
    for (; i + k <= n; i++) if (!strncasecmp(s + i, z, (size_t)k)) return i;
    return -1;
}
static void lx_html(Lang *l, const char *s, int n, LexState *sp, uint8_t *o) {
    static Lang *js, *css;
    if (!js) { js = sub("javascript"); css = sub("css"); }
    int m = (int)(sp->out & 15), el = (int)(sp->out >> 4 & 3), back = (int)(sp->out >> 6 & 15), i = 0;
    uint64_t in = sp->in;
    while (i < n || (m == H_TAG && 0)) {
        if (m == H_COM) { int e = findz(s, n, i, "-->"), k = e < 0 ? n : e + 3; mk(o, i, k, T_COMMENT); i = k; if (e >= 0) m = H_TEXT; continue; }
        if (m == H_JS || m == H_CSS) {
            int e = casefind(s, n, i, m == H_JS ? "</script" : "</style"), k = e < 0 ? n : e;
            if (m == H_JS) lx_code(js, s + i, k - i, &in, o + i); else lx_css(css, s + i, k - i, &in, o + i);
            i = k; if (e >= 0) { m = H_TEXT; in = 0; } continue;
        }
        if (m == H_PHP) {
            int e = findz(s, n, i, "?>"), k = e < 0 ? n : e;
            lx_code(l, s + i, k - i, &in, o + i);
            if (e >= 0 && (in & 0xFF) == M_BLOCK) e = -1, lx_code(l, s + k, n - k, &in, o + k), k = n;
            i = k; if (e >= 0) { mk(o, i, i + 2, T_PREPROC); i += 2; m = back; in = 0; } continue;
        }
        if (has(s, n, i, "<?php") || has(s, n, i, "<?=")) {
            int k = s[i + 2] == '=' ? 3 : 5;
            mk(o, i, i + k, T_PREPROC); i += k;
            if (l->flags & F_PHP) { back = m; m = H_PHP; in = 0; }
            continue;
        }
        if (s[i] == '{' && i + 1 < n && (s[i + 1] == '{' || s[i + 1] == '%' || s[i + 1] == '#')) {   // Django, Jinja, Vue, Blade
            const char *z = s[i + 1] == '{' ? "}}" : s[i + 1] == '%' ? "%}" : "#}";
            int e = findz(s, n, i, z), k = e < 0 ? n : e + 2;
            mk(o, i, k, s[i + 1] == '#' ? T_COMMENT : T_VAR);
            if (s[i + 1] == '%') { int a = i + 2; while (a < k && !isalpha((unsigned char)s[a])) a++; int b = a; while (b < k && isword((unsigned char)s[b])) b++; mk(o, a, b, T_CONTROL); }
            i = k; continue;
        }
        if (m == H_STR1 || m == H_STR2) {
            char q = m == H_STR1 ? '\'' : '"';
            o[i] = T_STRING;
            if (s[i++] == q) m = H_TAG;
            continue;
        }
        if (m == H_TAG) {
            char c = s[i];
            if (c == '>') {
                bool self = i && s[i - 1] == '/';
                o[i++] = T_PUNCT; m = self ? H_TEXT : el == 1 ? H_JS : el == 2 ? H_CSS : H_TEXT; el = 0; in = 0;
            } else if (c == '"' || c == '\'') { o[i++] = T_STRING; m = c == '"' ? H_STR2 : H_STR1; }
            else if (id0(c) || c == '@' || c == ':') { int k = i + 1; while (k < n && (isword((unsigned char)s[k]) || strchr("-:.@", s[k]))) k++; mk(o, i, k, T_ATTR); i = k; }
            else { o[i] = isspace((unsigned char)c) ? T_NONE : T_PUNCT; i++; }
            continue;
        }
        if (has(s, n, i, "<!--")) { m = H_COM; continue; }
        if (s[i] == '<' && i + 1 < n && (id0(s[i + 1]) || strchr("/!?", s[i + 1]))) {
            int k = i + 1; while (k < n && strchr("/!?", s[k])) k++;
            mk(o, i, k, T_PUNCT);
            int b = k; while (k < n && (isword((unsigned char)s[k]) || strchr("-:.", s[k]))) k++;
            mk(o, b, k, T_TAG);
            el = b != i + 1 || (l->flags & F_XML) ? 0 : k - b == 6 && !strncasecmp(s + b, "script", 6) ? 1 : k - b == 5 && !strncasecmp(s + b, "style", 5) ? 2 : 0;
            m = H_TAG; i = k; continue;
        }
        if (s[i] == '&') { int k = i + 1; while (k < n && (isalnum((unsigned char)s[k]) || s[k] == '#')) k++; if (k < n && s[k] == ';') { mk(o, i, k + 1, T_ESCAPE); i = k + 1; continue; } }
        o[i++] = T_NONE;
    }
    sp->out = (uint32_t)(m | el << 4 | back << 6);
    sp->in = in;
}

// ── Markdown ── out: 0 text, else 1 + language index of the open fence
static void lx_md(const char *s, int n, LexState *sp, uint8_t *o) {
    int i = 0;
    while (i < n && s[i] == ' ') i++;
    bool fence = has(s, n, i, "```") || has(s, n, i, "~~~");
    if (sp->out) {
        if (fence) { mk(o, 0, n, T_PUNCT); *sp = (LexState){0}; return; }
        Lang *l = &LANGS[sp->out - 1];
        LexState in = {sp->in, 0};
        if (l->lexer == LX_CODE || l->lexer == LX_CSS || l->lexer == LX_CONF || l->lexer == LX_DIFF) in = lex_line(l, s, n, in, o);
        else if (l->flags & F_PHP) lx_code(l, s, n, &in.in, o);
        else mk(o, 0, n, T_CODE);
        sp->in = in.in;
        return;
    }
    if (fence) {
        int a = i; while (a < n && (s[a] == '`' || s[a] == '~')) a++;
        int b = a; while (b < n && isalnum((unsigned char)s[b])) b++;
        Lang *l = lang_named(s + a, b - a);
        mk(o, 0, a, T_PUNCT); mk(o, a, n, T_ATTR);
        sp->out = (uint32_t)(l ? l - LANGS : 0) + 1; sp->in = 0;
        return;
    }
    mk(o, 0, i, T_NONE);
    if (i < n && s[i] == '#') { int k = i; while (k < n && s[k] == '#') k++; if (k == n || s[k] == ' ') { mk(o, i, n, T_HEAD); return; } }
    if (i < n && s[i] == '>') { mk(o, i, n, T_COMMENT); return; }
    if (i + 1 < n && strchr("-*+", s[i]) && s[i + 1] == ' ') { o[i] = T_KEYWORD; i++; if (has(s, n, i, " [ ] ") || has(s, n, i, " [x] ")) { mk(o, i, i + 4, T_CONST); i += 4; } }
    else if (i < n && isdigit((unsigned char)s[i])) { int k = i; while (k < n && isdigit((unsigned char)s[k])) k++; if (k < n && s[k] == '.') { mk(o, i, k + 1, T_KEYWORD); i = k + 1; } }
    while (i < n) {
        char c = s[i];
        if (c == '\\' && i + 1 < n) { mk(o, i, i + 2, T_NONE); i += 2; continue; }
        if (c == '`') { int e = findz(s, n, i + 1, "`"); if (e > 0) { mk(o, i, e + 1, T_CODE); i = e + 1; continue; } }
        if ((c == '*' || c == '_') && i + 1 < n && s[i + 1] == c) { char z[3] = {c, c, 0}; int e = findz(s, n, i + 2, z); if (e > 0) { mk(o, i, e + 2, T_BOLD); i = e + 2; continue; } }
        if ((c == '*' || (c == '_' && !(i && isword((unsigned char)s[i - 1])))) && i + 1 < n && s[i + 1] != ' ') { char z[2] = {c, 0}; int e = findz(s, n, i + 1, z); if (e > 0) { mk(o, i, e + 1, T_ITALIC); i = e + 1; continue; } }
        if (c == '[') { int e = findz(s, n, i, "]("), z = e < 0 ? -1 : findz(s, n, e, ")"); if (z > 0) { mk(o, i, e + 1, T_FUNC); mk(o, e + 1, z + 1, T_LINK); i = z + 1; continue; } }
        if (has(s, n, i, "http://") || has(s, n, i, "https://")) { int k = i; while (k < n && !isspace((unsigned char)s[k]) && !strchr(")>\"", s[k])) k++; mk(o, i, k, T_LINK); i = k; continue; }
        if (c == '|') { o[i++] = T_PUNCT; continue; }
        o[i++] = T_NONE;
    }
}

// ── key/value formats ── state 1/2: inside a TOML triple string
static void lx_conf(Lang *l, const char *s, int n, uint64_t *sp, uint8_t *o) {
    bool toml = !strcmp(l->name, "toml"), yaml = !strcmp(l->name, "yaml"), key = true;
    int i = 0;
    if (*sp) { const char *z = *sp == 1 ? "\"\"\"" : "'''"; int e = findz(s, n, 0, z), k = e < 0 ? n : e + 3; mk(o, 0, k, T_STRING); i = k; if (e < 0) return; *sp = 0; key = false; }
    while (i < n && isspace((unsigned char)s[i])) o[i++] = T_NONE;
    if (!yaml && i < n && s[i] == '[' && key) {
        int e = i; while (e < n && s[e] != '#') e++;
        while (e > i && isspace((unsigned char)s[e - 1])) e--;
        if (s[e - 1] == ']') { mk(o, i, e, T_HEAD); i = e; }
    }
    while (yaml && i + 1 < n && s[i] == '-' && s[i + 1] == ' ') { o[i++] = T_PUNCT; o[i++] = T_NONE; }
    if (key) {
        int k = i; char q = 0;
        while (k < n) {
            if (q) { if (s[k] == q) q = 0; } else if (s[k] == '"' || s[k] == '\'') q = s[k];
            else if (s[k] == '#' || (yaml ? s[k] == ':' && (k + 1 == n || s[k + 1] == ' ') : s[k] == '=')) break;
            k++;
        }
        if (k < n && s[k] != '#') { mk(o, i, k, T_FIELD); o[k] = T_PUNCT; i = k + 1; }
    }
    while (i < n) {
        char c = s[i];
        if ((c == '#' || (c == ';' && (l->flags & F_SEMI))) && (i == 0 || isspace((unsigned char)s[i - 1]))) { mk(o, i, n, T_COMMENT); return; }
        if (toml && (has(s, n, i, "\"\"\"") || has(s, n, i, "'''"))) { int e = findz(s, n, i + 3, c == '"' ? "\"\"\"" : "'''"), k = e < 0 ? n : e + 3; mk(o, i, k, T_STRING); if (e < 0) *sp = c == '"' ? 1 : 2; i = k; continue; }
        if (c == '"' || c == '\'') { int e = i + 1; while (e < n && s[e] != c) e += s[e] == '\\' && c == '"' ? 2 : 1; e = MIN(n, e + 1); mk(o, i, e, T_STRING); i = e; continue; }
        if (c == '$' || c == '&' || (c == '*' && yaml)) { int k = i + 1; while (k < n && (isword((unsigned char)s[k]) || strchr("{}-", s[k]))) k++; mk(o, i, k, T_VAR); i = k; continue; }
        if (isalnum((unsigned char)c) || c == '-') {
            int k = i; while (k < n && !isspace((unsigned char)s[k]) && !strchr(",]}#=", s[k])) k++;
            if (k == i) k++;
            bool num = isdigit((unsigned char)s[i]) || (s[i] == '-' && k > i + 1 && isdigit((unsigned char)s[i + 1]));
            static const char *lit[] = {"true", "false", "null", "yes", "no", "on", "off"};
            Tok t = num ? T_NUMBER : yaml ? T_STRING : T_NONE;
            for (int a = 0; a < LEN(lit); a++) if ((int)strlen(lit[a]) == k - i && !strncasecmp(lit[a], s + i, (size_t)(k - i))) t = T_CONST;
            mk(o, i, k, t); i = k; continue;
        }
        o[i] = isspace((unsigned char)c) ? T_NONE : strchr("[]{},|>=:", c) ? T_PUNCT : yaml ? T_STRING : T_NONE; i++;
    }
}

LexState lex_line(Lang *l, const char *s, int n, LexState st, uint8_t *o) {
    switch (l->lexer) {
    case LX_CODE: lx_code(l, s, n, &st.in, o); break;
    case LX_HTML: lx_html(l, s, n, &st, o); break;
    case LX_CSS: lx_css(l, s, n, &st.in, o); break;
    case LX_MD: lx_md(s, n, &st, o); break;
    case LX_CONF: lx_conf(l, s, n, &st.in, o); break;
    case LX_DIFF: mk(o, 0, n, !n ? T_NONE : s[0] == '#' ? T_COMMENT : has(s, n, 0, "@@") ? T_FUNC : has(s, n, 0, "+++") || has(s, n, 0, "---") || has(s, n, 0, "diff ") ? T_HEAD : s[0] == '+' ? T_ADD : s[0] == '-' ? T_DEL : T_NONE); break;
    default: mk(o, 0, n, T_NONE);
    }
    return st;
}
