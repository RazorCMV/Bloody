#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

char *blood_bf_zip_entry(const wchar_t *zip, const wchar_t *wanted, size_t *len);
int blood_bf_zip_write(const wchar_t *path, const char *const *names, const char *const *data, const size_t *sizes, int count);

enum { TO_TXT = 10, TO_MD, TO_HTML, TO_DOCX, TO_PDF };
enum { PLAIN = 0, HEAD1, HEAD2, HEAD3, BULLET, NUMBER, CODE };
#define BOLD 1
#define ITALIC 2

typedef struct {
    wchar_t *text;
    uint8_t *look;
    size_t len, room;
    struct { size_t from; int kind; } *para;
    size_t paras, para_room;
    int open, failed;
} Doc;

static void begin(Doc *d, int kind) {
    if (d->paras == d->para_room) {
        size_t room = d->para_room * 2 + 256;
        void *more = realloc(d->para, room * sizeof *d->para);
        if (!more) { d->failed = 1; return; }
        d->para = more;
        d->para_room = room;
    }
    d->para[d->paras].from = d->len;
    d->para[d->paras++].kind = kind;
    d->open = 1;
}

static void put(Doc *d, wchar_t c, int look) {
    if (!d->open) begin(d, PLAIN);
    if (d->len + 1 >= d->room) {
        size_t room = d->room * 2 + 4096;
        if (room > (32u << 20)) { d->failed = 1; return; }
        wchar_t *t = realloc(d->text, room * sizeof *t);
        if (t) d->text = t;
        uint8_t *l = realloc(d->look, room);
        if (l) d->look = l;
        if (!t || !l) { d->failed = 1; return; }
        d->room = room;
    }
    d->text[d->len] = c;
    d->look[d->len++] = (uint8_t)look;
}

static size_t para_end(const Doc *d, size_t k) { return k + 1 < d->paras ? d->para[k + 1].from : d->len; }
static size_t para_len(const Doc *d) { return d->paras ? d->len - d->para[d->paras - 1].from : 0; }

static wchar_t *decode(const char *bytes, size_t n) {
    if (n >= 2 && (uint8_t)bytes[0] == 0xFF && (uint8_t)bytes[1] == 0xFE) {
        size_t units = (n - 2) / 2;
        wchar_t *w = calloc(units + 1, sizeof *w);
        if (w) memcpy(w, bytes + 2, units * 2);
        return w;
    }
    if (n >= 3 && !memcmp(bytes, "\xEF\xBB\xBF", 3)) { bytes += 3; n -= 3; }
    UINT page = CP_UTF8;
    int units = n ? MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, bytes, (int)n, NULL, 0) : 0;
    if (n && !units) { page = CP_ACP; units = MultiByteToWideChar(page, 0, bytes, (int)n, NULL, 0); }
    wchar_t *w = calloc((size_t)units + 1, sizeof *w);
    if (w && units) MultiByteToWideChar(page, 0, bytes, (int)n, w, units);
    return w;
}

static void read_text(Doc *d, const wchar_t *s) {
    while (*s) {
        begin(d, PLAIN);
        for (; *s && *s != L'\n'; s++) if (*s != L'\r') put(d, *s, 0);
        if (*s) s++;
    }
}

static void inline_md(Doc *d, const wchar_t *s, const wchar_t *end) {
    int look = 0, code = 0;
    while (s < end) {
        if (*s == L'\\' && s + 1 < end && wcschr(L"\\`*_[]()#+-.!", s[1])) { put(d, s[1], look); s += 2; continue; }
        if (*s == L'`') { code = !code; s++; continue; }
        if (!code && (*s == L'*' || *s == L'_')) {
            int twice = s + 1 < end && s[1] == *s;
            if (*s == L'_' && !twice && s + 1 < end && iswalnum(s[1]) && para_len(d) && iswalnum(d->text[d->len - 1])) { put(d, *s++, look); continue; }
            if (!twice && (s + 1 >= end || s[1] == L' ') && (!para_len(d) || d->text[d->len - 1] == L' ')) { put(d, *s++, look); continue; }
            look ^= twice ? BOLD : ITALIC;
            s += twice ? 2 : 1;
            continue;
        }
        if (!code && *s == L'[') {
            const wchar_t *close = s + 1;
            while (close < end && *close != L']') close++;
            if (close + 1 < end && close[1] == L'(') {
                const wchar_t *paren = close + 2;
                while (paren < end && *paren != L')') paren++;
                if (paren < end) {
                    for (const wchar_t *c = s + 1; c < close; c++) put(d, *c, look);
                    s = paren + 1;
                    continue;
                }
            }
        }
        put(d, *s++, look);
    }
}

static void read_md(Doc *d, const wchar_t *s) {
    int fenced = 0, joining = 0;
    while (*s) {
        const wchar_t *end = wcschr(s, L'\n');
        const wchar_t *next = end ? end + 1 : s + wcslen(s);
        if (!end) end = next;
        if (end > s && end[-1] == L'\r') end--;
        const wchar_t *p = s;
        while (p < end && (*p == L' ' || *p == L'\t')) p++;
        if (end - p >= 3 && !wcsncmp(p, L"```", 3)) { fenced = !fenced; joining = 0; }
        else if (fenced) { begin(d, CODE); for (const wchar_t *c = s; c < end; c++) put(d, *c, 0); }
        else if (p == end) joining = 0;
        else {
            int hashes = 0;
            while (p + hashes < end && p[hashes] == L'#') hashes++;
            const wchar_t *digits = p;
            while (digits < end && iswdigit(*digits)) digits++;
            if (hashes && p + hashes < end && p[hashes] == L' ') {
                begin(d, hashes == 1 ? HEAD1 : hashes == 2 ? HEAD2 : HEAD3);
                inline_md(d, p + hashes + 1, end);
                joining = 0;
            } else if (end - p >= 2 && (*p == L'-' || *p == L'*' || *p == L'+') && p[1] == L' ') {
                begin(d, BULLET);
                inline_md(d, p + 2, end);
                joining = 1;
            } else if (digits > p && end - digits >= 2 && *digits == L'.' && digits[1] == L' ') {
                begin(d, NUMBER);
                inline_md(d, digits + 2, end);
                joining = 1;
            } else {
                if (joining) put(d, L' ', 0); else begin(d, PLAIN);
                inline_md(d, p, end);
                joining = 1;
            }
        }
        s = next;
    }
}

static unsigned entity(const wchar_t **s) {
    static const struct { const wchar_t *name; unsigned c; } named[] = {
        { L"amp;", '&' }, { L"lt;", '<' }, { L"gt;", '>' }, { L"quot;", '"' }, { L"apos;", '\'' }, { L"nbsp;", 160 },
        { L"copy;", 169 }, { L"reg;", 174 }, { L"ndash;", 8211 }, { L"mdash;", 8212 }, { L"hellip;", 8230 },
        { L"lsquo;", 8216 }, { L"rsquo;", 8217 }, { L"ldquo;", 8220 }, { L"rdquo;", 8221 } };
    const wchar_t *p = *s + 1;
    if (*p == L'#') {
        int hex = p[1] == L'x' || p[1] == L'X';
        wchar_t *stop = NULL;
        unsigned long v = wcstoul(p + 1 + hex, &stop, hex ? 16 : 10);
        if (stop && *stop == L';' && v && v < 0x110000) { *s = stop + 1; return (unsigned)v; }
        return 0;
    }
    for (int k = 0; k < (int)(sizeof named / sizeof *named); k++) {
        size_t n = wcslen(named[k].name);
        if (!wcsncmp(p, named[k].name, n)) { *s = p + n; return named[k].c; }
    }
    return 0;
}

static void put_code(Doc *d, unsigned c, int look) {
    if (c < 0x10000) put(d, (wchar_t)c, look);
    else { put(d, (wchar_t)(0xD800 + ((c - 0x10000) >> 10)), look); put(d, (wchar_t)(0xDC00 + ((c - 0x10000) & 1023)), look); }
}

static const wchar_t *tag(const wchar_t *s, wchar_t name[32], int *closing) {
    const wchar_t *p = s + 1;
    *closing = *p == L'/';
    if (*closing) p++;
    int n = 0;
    while (*p && n < 31 && (iswalnum(*p) || *p == L':' || *p == L'-' || *p == L'!')) name[n++] = (wchar_t)towlower(*p++);
    name[n] = 0;
    wchar_t quote = 0;
    while (*p && (quote || *p != L'>')) {
        if (quote) { if (*p == quote) quote = 0; }
        else if (*p == L'"' || *p == L'\'') quote = *p;
        p++;
    }
    return *p ? p + 1 : p;
}

static void read_html(Doc *d, const wchar_t *s) {
    int look = 0, pre = 0, skip = 0, space = 0, numbered = 0, kind = PLAIN, fresh = 1;
    while (*s && !d->failed) {
        if (!wcsncmp(s, L"<!--", 4)) {
            const wchar_t *end = wcsstr(s + 4, L"-->");
            s = end ? end + 3 : s + wcslen(s);
            continue;
        }
        if (*s == L'<' && (iswalpha(s[1]) || s[1] == L'/' || s[1] == L'!')) {
            wchar_t name[32];
            int closing;
            s = tag(s, name, &closing);
            if (!wcscmp(name, L"script") || !wcscmp(name, L"style") || !wcscmp(name, L"head") || !wcscmp(name, L"title")) skip = !closing;
            else if (!wcscmp(name, L"b") || !wcscmp(name, L"strong")) look = closing ? look & ~BOLD : look | BOLD;
            else if (!wcscmp(name, L"i") || !wcscmp(name, L"em")) look = closing ? look & ~ITALIC : look | ITALIC;
            else if (!wcscmp(name, L"ol")) numbered = !closing;
            else if (!wcscmp(name, L"br")) { fresh = 1; space = 0; }
            else {
                int block = !wcscmp(name, L"p") || !wcscmp(name, L"div") || !wcscmp(name, L"li") || !wcscmp(name, L"ul") ||
                    !wcscmp(name, L"tr") || !wcscmp(name, L"table") || !wcscmp(name, L"pre") || !wcscmp(name, L"blockquote") ||
                    (name[0] == L'h' && iswdigit(name[1]) && !name[2]);
                if (!block) continue;
                if (!wcscmp(name, L"pre")) pre = !closing;
                kind = closing ? PLAIN : !wcscmp(name, L"li") ? (numbered ? NUMBER : BULLET) : pre ? CODE
                     : name[0] == L'h' ? (name[1] == L'1' ? HEAD1 : name[1] == L'2' ? HEAD2 : HEAD3) : kind == BULLET || kind == NUMBER ? kind : PLAIN;
                fresh = 1;
                space = 0;
            }
            continue;
        }
        if (skip) { s++; continue; }
        unsigned c = 0;
        if (*s == L'&') c = entity(&s);
        if (!c) {
            c = *s++;
            if (!pre && (c == L' ' || c == L'\n' || c == L'\r' || c == L'\t')) { space = 1; continue; }
            if (c == L'\r') continue;
            if (c == L'\n') { fresh = 1; kind = CODE; continue; }
        }
        if (fresh) { begin(d, pre ? CODE : kind); fresh = 0; space = 0; }
        if (space && para_len(d)) put(d, L' ', look & d->look[d->len - 1]);
        space = 0;
        put_code(d, c, look);
    }
}

static void read_docx(Doc *d, const wchar_t *s) {
    int look = 0, in_text = 0, in_props = 0;
    while (*s && !d->failed) {
        if (*s == L'<') {
            const wchar_t *at = s;
            wchar_t name[32];
            int closing;
            s = tag(s, name, &closing);
            int alone = s - at >= 2 && s[-2] == L'/';
            if (!wcscmp(name, L"w:p")) { if (!closing) begin(d, PLAIN); }
            else if (!wcscmp(name, L"w:r")) { if (!closing) look = 0; }
            else if (!wcscmp(name, L"w:rpr")) in_props = !closing && !alone;
            else if (!wcscmp(name, L"w:t")) in_text = !closing && !alone;
            else if (!wcscmp(name, L"w:tab") && !closing && alone && !in_props) put(d, L'\t', look);
            else if (!wcscmp(name, L"w:br")) begin(d, d->paras ? d->para[d->paras - 1].kind : PLAIN);
            else if (in_props && (!wcscmp(name, L"w:b") || !wcscmp(name, L"w:i"))) {
                const wchar_t *off = wcsstr(at, L"w:val=\"");
                if (!(off && off < s && (off[7] == L'0' || off[7] == L'f'))) look |= name[2] == L'b' ? BOLD : ITALIC;
            } else if (!wcscmp(name, L"w:pstyle") && d->paras) {
                const wchar_t *v = wcsstr(at, L"w:val=\"");
                if (v && v < s) {
                    v += 7;
                    if (!_wcsnicmp(v, L"Heading", 7)) d->para[d->paras - 1].kind = v[7] == L'1' ? HEAD1 : v[7] == L'2' ? HEAD2 : HEAD3;
                    else if (!_wcsnicmp(v, L"Title", 5)) d->para[d->paras - 1].kind = HEAD1;
                    else if (!_wcsnicmp(v, L"ListNumber", 10)) d->para[d->paras - 1].kind = NUMBER;
                    else if (!_wcsnicmp(v, L"ListBullet", 10)) d->para[d->paras - 1].kind = BULLET;
                    else if (!_wcsnicmp(v, L"Code", 4)) d->para[d->paras - 1].kind = CODE;
                }
            } else if (!wcscmp(name, L"w:numpr") && !closing && d->paras && d->para[d->paras - 1].kind == PLAIN) d->para[d->paras - 1].kind = BULLET;
            continue;
        }
        if (!in_text) { s++; continue; }
        unsigned c = *s == L'&' ? entity(&s) : 0;
        if (!c) c = *s++;
        put_code(d, c, look);
    }
}

static void read_odt(Doc *d, const wchar_t *s) {
    int depth = 0, list = 0, body = 0;
    while (*s && !d->failed) {
        if (*s == L'<') {
            const wchar_t *at = s;
            wchar_t name[32];
            int closing;
            s = tag(s, name, &closing);
            int alone = s - at >= 2 && s[-2] == L'/';
            if (!wcscmp(name, L"office:body")) body = !closing;
            else if (!wcscmp(name, L"text:list")) { if (!alone) list += closing ? -1 : 1; }
            else if (!wcscmp(name, L"text:p") || !wcscmp(name, L"text:h")) {
                if (closing) { depth--; continue; }
                int kind = list > 0 ? BULLET : PLAIN;
                if (name[5] == L'h') {
                    const wchar_t *v = wcsstr(at, L"text:outline-level=\"");
                    kind = v && v < s && v[20] == L'2' ? HEAD2 : v && v < s && v[20] != L'1' ? HEAD3 : HEAD1;
                }
                begin(d, kind);
                if (!alone) depth++;
            } else if (!wcscmp(name, L"text:tab")) put(d, L'\t', 0);
            else if (!wcscmp(name, L"text:s")) put(d, L' ', 0);
            else if (!wcscmp(name, L"text:line-break")) begin(d, PLAIN);
            continue;
        }
        if (!body || depth <= 0) { s++; continue; }
        unsigned c = *s == L'&' ? entity(&s) : 0;
        if (!c) c = *s++;
        put_code(d, c, 0);
    }
}

typedef struct { char *at; size_t len, room; int failed; } Out;

static void bytes(Out *o, const char *s, size_t n) {
    if (o->len + n + 1 > o->room) {
        size_t room = (o->len + n + 1) * 2 + 4096;
        char *more = realloc(o->at, room);
        if (!more) { o->failed = 1; return; }
        o->at = more;
        o->room = room;
    }
    memcpy(o->at + o->len, s, n);
    o->len += n;
    o->at[o->len] = 0;
}
static void str(Out *o, const char *s) { bytes(o, s, strlen(s)); }

static void chars(Out *o, const wchar_t *s, size_t n) {
    char piece[1024];
    while (n) {
        size_t take = n > 200 ? 200 : n;
        if (take < n && s[take - 1] >= 0xD800 && s[take - 1] < 0xDC00) take--;
        int got = WideCharToMultiByte(CP_UTF8, 0, s, (int)take, piece, sizeof piece, NULL, NULL);
        bytes(o, piece, (size_t)got);
        s += take;
        n -= take;
    }
}

static void escaped(Out *o, const wchar_t *s, size_t n) {
    size_t from = 0;
    for (size_t k = 0; k <= n; k++) {
        const char *as = k == n ? "" : s[k] == L'&' ? "&amp;" : s[k] == L'<' ? "&lt;" : s[k] == L'>' ? "&gt;" : s[k] == L'"' ? "&quot;"
                       : s[k] < 32 && s[k] != L'\t' ? " " : NULL;
        if (!as) continue;
        chars(o, s + from, k - from);
        str(o, as);
        from = k + 1;
    }
}

static size_t run_end(const Doc *d, size_t from, size_t end) {
    size_t k = from + 1;
    while (k < end && d->look[k] == d->look[from]) k++;
    return k;
}

static void write_txt(const Doc *d, Out *o) {
    int number = 0;
    for (size_t p = 0; p < d->paras; p++) {
        int kind = d->para[p].kind;
        number = kind == NUMBER ? number + 1 : 0;
        if (kind == BULLET) str(o, "- ");
        if (kind == NUMBER) { char n[24]; snprintf(n, sizeof n, "%d. ", number); str(o, n); }
        chars(o, d->text + d->para[p].from, para_end(d, p) - d->para[p].from);
        str(o, "\r\n");
    }
}

static void write_md(const Doc *d, Out *o) {
    int number = 0;
    for (size_t p = 0; p < d->paras; p++) {
        int kind = d->para[p].kind, after = p + 1 < d->paras ? d->para[p + 1].kind : -1;
        size_t from = d->para[p].from, end = para_end(d, p);
        number = kind == NUMBER ? number + 1 : 0;
        if (kind == CODE) {
            if (!p || d->para[p - 1].kind != CODE) str(o, "```\n");
            chars(o, d->text + from, end - from);
            str(o, "\n");
            if (after != CODE) str(o, "```\n\n");
            continue;
        }
        if (from == end) continue;
        if (kind == HEAD1) str(o, "# ");
        if (kind == HEAD2) str(o, "## ");
        if (kind == HEAD3) str(o, "### ");
        if (kind == BULLET) str(o, "- ");
        if (kind == NUMBER) { char n[24]; snprintf(n, sizeof n, "%d. ", number); str(o, n); }
        for (size_t at = from, stop; at < end; at = stop) {
            stop = run_end(d, at, end);
            const char *mark = d->look[at] == (BOLD | ITALIC) ? "***" : d->look[at] == BOLD ? "**" : d->look[at] == ITALIC ? "*" : "";
            size_t head = at, tail = stop;
            while (head < tail && d->text[head] == L' ') head++;
            while (tail > head && d->text[tail - 1] == L' ') tail--;
            if (head == tail) mark = "";
            for (size_t k = at; k < head; k++) str(o, " ");
            str(o, mark);
            for (size_t k = head; k < tail; k++) {
                if (wcschr(L"\\`*[]", d->text[k]) || (k == from && kind == PLAIN && wcschr(L"#-+", d->text[k]))) str(o, "\\");
                size_t take = d->text[k] >= 0xD800 && d->text[k] < 0xDC00 && k + 1 < tail ? 2 : 1;
                chars(o, d->text + k, take);
                k += take - 1;
            }
            str(o, mark);
            for (size_t k = tail; k < stop; k++) str(o, " ");
        }
        str(o, (kind == BULLET || kind == NUMBER) && after == kind ? "\n" : "\n\n");
    }
}

static void write_html(const Doc *d, Out *o) {
    str(o, "<!doctype html>\n<html><head><meta charset=\"utf-8\"><style>body{font:16px/1.55 Segoe UI,sans-serif;max-width:44em;margin:2em auto;padding:0 1em}pre{margin:0;white-space:pre-wrap}</style></head><body>\n");
    static const char *const open[] = { "<p>", "<h1>", "<h2>", "<h3>", "<li>", "<li>", "<pre>" };
    static const char *const close[] = { "</p>\n", "</h1>\n", "</h2>\n", "</h3>\n", "</li>\n", "</li>\n", "</pre>\n" };
    int list = 0;
    for (size_t p = 0; p < d->paras; p++) {
        int kind = d->para[p].kind, wanted = kind == BULLET || kind == NUMBER ? kind : 0;
        size_t from = d->para[p].from, end = para_end(d, p);
        if (list != wanted) {
            if (list) str(o, list == BULLET ? "</ul>\n" : "</ol>\n");
            if (wanted) str(o, wanted == BULLET ? "<ul>\n" : "<ol>\n");
            list = wanted;
        }
        str(o, open[kind]);
        if (from == end && kind == PLAIN) str(o, "<br>");
        for (size_t at = from, stop; at < end; at = stop) {
            stop = run_end(d, at, end);
            if (d->look[at] & BOLD) str(o, "<b>");
            if (d->look[at] & ITALIC) str(o, "<i>");
            escaped(o, d->text + at, stop - at);
            if (d->look[at] & ITALIC) str(o, "</i>");
            if (d->look[at] & BOLD) str(o, "</b>");
        }
        str(o, close[kind]);
    }
    if (list) str(o, list == BULLET ? "</ul>\n" : "</ol>\n");
    str(o, "</body></html>\n");
}

static int write_docx(const Doc *d, const wchar_t *to) {
    Out body = { 0 }, styles = { 0 };
    str(&body, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>");
    static const char *const style[] = { NULL, "Heading1", "Heading2", "Heading3", "ListBullet", "ListNumber", "Code" };
    for (size_t p = 0; p < d->paras; p++) {
        int kind = d->para[p].kind;
        size_t from = d->para[p].from, end = para_end(d, p);
        str(&body, "<w:p>");
        if (style[kind]) { str(&body, "<w:pPr><w:pStyle w:val=\""); str(&body, style[kind]); str(&body, "\"/></w:pPr>"); }
        for (size_t at = from, stop; at < end; at = stop) {
            stop = run_end(d, at, end);
            str(&body, "<w:r>");
            if (d->look[at]) {
                str(&body, "<w:rPr>");
                if (d->look[at] & BOLD) str(&body, "<w:b/>");
                if (d->look[at] & ITALIC) str(&body, "<w:i/>");
                str(&body, "</w:rPr>");
            }
            str(&body, "<w:t xml:space=\"preserve\">");
            escaped(&body, d->text + at, stop - at);
            str(&body, "</w:t></w:r>");
        }
        str(&body, "</w:p>");
    }
    str(&body, "</w:body></w:document>");
    str(&styles, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">");
    static const char *const defs[][3] = {
        { "Heading1", "heading 1", "<w:rPr><w:b/><w:sz w:val=\"36\"/></w:rPr>" },
        { "Heading2", "heading 2", "<w:rPr><w:b/><w:sz w:val=\"30\"/></w:rPr>" },
        { "Heading3", "heading 3", "<w:rPr><w:b/><w:sz w:val=\"26\"/></w:rPr>" },
        { "ListBullet", "List Bullet", "<w:pPr><w:numPr><w:numId w:val=\"1\"/></w:numPr></w:pPr>" },
        { "ListNumber", "List Number", "<w:pPr><w:numPr><w:numId w:val=\"2\"/></w:numPr></w:pPr>" },
        { "Code", "Code", "<w:rPr><w:rFonts w:ascii=\"Consolas\" w:hAnsi=\"Consolas\"/></w:rPr>" } };
    for (int k = 0; k < 6; k++) {
        str(&styles, "<w:style w:type=\"paragraph\" w:styleId=\""); str(&styles, defs[k][0]);
        str(&styles, "\"><w:name w:val=\""); str(&styles, defs[k][1]); str(&styles, "\"/>");
        str(&styles, defs[k][2]); str(&styles, "</w:style>");
    }
    str(&styles, "</w:styles>");
    const char *numbering = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
        "<w:abstractNum w:abstractNumId=\"0\"><w:lvl w:ilvl=\"0\"><w:numFmt w:val=\"bullet\"/><w:lvlText w:val=\"\xE2\x80\xA2\"/><w:pPr><w:ind w:left=\"720\" w:hanging=\"360\"/></w:pPr></w:lvl></w:abstractNum>"
        "<w:abstractNum w:abstractNumId=\"1\"><w:lvl w:ilvl=\"0\"><w:start w:val=\"1\"/><w:numFmt w:val=\"decimal\"/><w:lvlText w:val=\"%1.\"/><w:pPr><w:ind w:left=\"720\" w:hanging=\"360\"/></w:pPr></w:lvl></w:abstractNum>"
        "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num><w:num w:numId=\"2\"><w:abstractNumId w:val=\"1\"/></w:num></w:numbering>";
    const char *types = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
        "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
        "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/></Types>";
    const char *rels = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>";
    const char *own = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/></Relationships>";
    int ok = 0;
    if (!body.failed && !styles.failed) {
        const char *names[] = { "[Content_Types].xml", "_rels/.rels", "word/document.xml", "word/styles.xml", "word/numbering.xml", "word/_rels/document.xml.rels" };
        const char *data[] = { types, rels, body.at, styles.at, numbering, own };
        size_t sizes[] = { strlen(types), strlen(rels), body.len, styles.len, strlen(numbering), strlen(own) };
        ok = blood_bf_zip_write(to, names, data, sizes, 6);
    }
    free(body.at);
    free(styles.at);
    return ok;
}

static int write_pdf(const Doc *d, const wchar_t *to) {
    HDC dc = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", NULL, NULL);
    if (!dc) return 0;
    DOCINFOW info = { sizeof info };
    info.lpszDocName = wcsrchr(to, L'\\') ? wcsrchr(to, L'\\') + 1 : to;
    info.lpszOutput = to;
    if (StartDocW(dc, &info) <= 0) { DeleteDC(dc); return 0; }
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    int margin = dpi * 3 / 4;
    int right = GetDeviceCaps(dc, HORZRES) - margin, bottom = GetDeviceCaps(dc, VERTRES) - margin;
    HFONT fonts[7][4] = { 0 };
    static const int points[] = { 11, 20, 16, 13, 11, 11, 10 };
    int ok = StartPage(dc) > 0, y = margin, number = 0;
    SetBkMode(dc, TRANSPARENT);
    for (size_t p = 0; ok && p < d->paras; p++) {
        int kind = d->para[p].kind;
        size_t from = d->para[p].from, end = para_end(d, p);
        number = kind == NUMBER ? number + 1 : 0;
        int height = points[kind] * dpi / 72, line = height * 14 / 10;
        int left = margin + (kind == BULLET || kind == NUMBER ? dpi / 3 : 0), x = left, first = 1;
        size_t at = from;
        if (kind >= HEAD1 && kind <= HEAD3 && y > margin) y += line / 3;
        do {
            if (y + line > bottom) { ok = EndPage(dc) > 0 && StartPage(dc) > 0; SetBkMode(dc, TRANSPARENT); y = margin; if (!ok) break; }
            int look = at < end ? d->look[at] : 0;
            if (kind >= HEAD1 && kind <= HEAD3) look |= BOLD;
            size_t stop = at;
            while (stop < end && d->text[stop] != L' ' && d->look[stop] == d->look[at]) stop++;
            while (stop < end && d->text[stop] == L' ' && d->look[stop] == d->look[at]) stop++;
            HFONT *font = &fonts[kind][look & 3];
            if (!*font) *font = CreateFontW(-height, 0, 0, 0, look & BOLD ? FW_BOLD : FW_NORMAL, (look & ITALIC) != 0, 0, 0, DEFAULT_CHARSET,
                                            0, 0, CLEARTYPE_QUALITY, 0, kind == CODE ? L"Consolas" : L"Segoe UI");
            SelectObject(dc, *font);
            if (first && (kind == BULLET || kind == NUMBER)) {
                wchar_t mark[16];
                if (kind == BULLET) wcscpy(mark, L"\x2022");
                else _snwprintf(mark, 15, L"%d.", number);
                mark[15] = 0;
                TextOutW(dc, margin, y, mark, (int)wcslen(mark));
            }
            first = 0;
            int count = (int)(stop - at), trimmed = count;
            while (trimmed > 0 && d->text[at + trimmed - 1] == L' ') trimmed--;
            SIZE size = { 0 };
            GetTextExtentPoint32W(dc, d->text + at, trimmed, &size);
            if (x + size.cx > right && x > left) { x = left; y += line; continue; }
            if (x + size.cx > right) {
                INT fit = 0;
                GetTextExtentExPointW(dc, d->text + at, count, right - x, &fit, NULL, &size);
                count = fit > 0 ? fit : 1;
                stop = at + count;
            }
            if (count) TabbedTextOutW(dc, x, y, d->text + at, count, 0, NULL, left);
            GetTextExtentPoint32W(dc, d->text + at, count, &size);
            x += size.cx;
            at = stop;
        } while (at < end);
        y += line + (kind == PLAIN || (kind >= HEAD1 && kind <= HEAD3) ? line / 3 : 0);
    }
    if (ok) ok = EndPage(dc) > 0 && EndDoc(dc) > 0;
    else AbortDoc(dc);
    DeleteDC(dc);
    for (int k = 0; k < 7; k++) for (int l = 0; l < 4; l++) if (fonts[k][l]) DeleteObject(fonts[k][l]);
    return ok;
}

static char *whole(const wchar_t *path, size_t *len) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    char *out = NULL;
    DWORD got = 0;
    if (GetFileSizeEx(f, &size) && size.QuadPart < (16 << 20)) out = malloc((size_t)size.QuadPart + 1);
    if (out && (!ReadFile(f, out, (DWORD)size.QuadPart, &got, NULL) || got != size.QuadPart)) { free(out); out = NULL; }
    if (out) { out[got] = 0; *len = got; }
    CloseHandle(f);
    return out;
}

static int ends(const wchar_t *s, const wchar_t *tail) {
    size_t n = wcslen(s), m = wcslen(tail);
    return n >= m && !_wcsicmp(s + n - m, tail);
}

int blood_bf_to_document(const wchar_t *from, const wchar_t *to, uint32_t format) {
    int docx = ends(from, L".docx"), odt = ends(from, L".odt");
    size_t len = 0;
    char *raw = docx ? blood_bf_zip_entry(from, L"word/document.xml", &len)
              : odt ? blood_bf_zip_entry(from, L"content.xml", &len) : whole(from, &len);
    if (!raw) return 0;
    wchar_t *s = decode(raw, len);
    free(raw);
    if (!s) return 0;
    Doc d = { 0 };
    if (docx) read_docx(&d, s);
    else if (odt) read_odt(&d, s);
    else if (ends(from, L".md") || ends(from, L".markdown")) read_md(&d, s);
    else if (ends(from, L".html") || ends(from, L".htm")) read_html(&d, s);
    else read_text(&d, s);
    free(s);
    int ok = 0;
    if (!d.failed) {
        if (format == TO_DOCX) ok = write_docx(&d, to);
        else if (format == TO_PDF) ok = write_pdf(&d, to);
        else {
            Out o = { 0 };
            if (format == TO_TXT) write_txt(&d, &o);
            else if (format == TO_MD) write_md(&d, &o);
            else write_html(&d, &o);
            HANDLE f = o.failed ? INVALID_HANDLE_VALUE : CreateFileW(to, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD put_bytes = 0;
                ok = !o.len || (WriteFile(f, o.at, (DWORD)o.len, &put_bytes, NULL) && put_bytes == o.len);
                CloseHandle(f);
                if (!ok) DeleteFileW(to);
            }
            free(o.at);
        }
    }
    free(d.text);
    free(d.look);
    free(d.para);
    return ok;
}
