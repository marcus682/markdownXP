/* markdownXP.c - lecteur Markdown, C89.
   Windows (GUI) : gcc -std=c89 -Os -s -mwindows markdownXP.c -o markdownXP.exe -lgdi32 -lcomdlg32 -lshell32
   Unix/terminal : cc -std=c89 markdownXP.c -o markdownXP                                          */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#if defined(_WIN32) && !defined(MDV_CONSOLE)
#define GUI 1
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#endif

#define BOLD 1
#define ITAL 2
#define MONO 4
#define PATHLEN 1024
enum { PARA, HEAD, ITEM, QUOTE, CODE, RULE };

/* ---- fournis par l'interface ---- */
static void ui_block(int type, int level);
static void ui_word(const char *s, int n, int style, int link, int space);
static void ui_anchor(const char *title);
static void ui_table(const int *chars, int ncols);
static void ui_cell(int col);
static void ui_row(void);
static void ui_table_end(void);
static int ui_image(const char *url, int n, int link);

typedef struct { const char *s; int n; } Link;
static Link *links;
static int nlinks, caplinks;
static char curfile[PATHLEN];

static void *grow(void *p, size_t n) {
    p = realloc(p, n);
    if (!p) exit(1);
    return p;
}
static char *dupn(const char *s, size_t n) {
    char *d = (char *)grow(NULL, n + 1);
    memcpy(d, s, n); d[n] = 0;
    return d;
}
static int addlink(const char *s, size_t n) {
    if (nlinks == caplinks) links = (Link *)grow(links, (caplinks += 32) * sizeof *links);
    links[nlinks].s = s; links[nlinks].n = (int)n;
    return nlinks++;
}
static void norm(const char *s, char *out, int max) {
    static const char latin[] = "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    int n = 0;
    while (*s && n < max - 1) {
        unsigned char c = (unsigned char)*s++, d;
        if (c == ']' && *s == '(') { while (*s && *s != ')') s++; }
        else if (c == '<') { while (*s && *s++ != '>') ; }
        else if (c < 128) { if (isalnum(c)) out[n++] = (char)tolower(c); }
        else if (c == 0xC3 && *s) { d = (unsigned char)*s++; if (d >= 0x80 && d < 0xC0) out[n++] = latin[d - 0x80]; }
        else if (c == 0xC2 || c == 0xE2 || c >= 0xF0) { while ((*s & 0xC0) == 0x80) s++; }
        else out[n++] = (char)c;
    }
    out[n] = 0;
}
/* vrai si le titre correspond ; dup compte les titres identiques (#titre-1) */
static int anchor_match(const char *title, const char *want, int *dup) {
    char a[256], b[256];
    size_t n;
    norm(title, a, sizeof a); norm(want, b, sizeof b);
    if (!*b) return 0;
    if (!strcmp(a, b)) return 1;
    n = strlen(a);
    return n && !strncmp(a, b, n) && strspn(b + n, "0123456789") == strlen(b + n) && ++*dup == atoi(b + n);
}
static void decode(const char *in, char *out, int max) {
    unsigned int c;
    int n = 0;
    for (; *in && n < max - 1; in++) {
        if (*in == '%' && isxdigit((unsigned char)in[1]) && isxdigit((unsigned char)in[2])) {
            sscanf(in + 1, "%2x", &c); out[n++] = (char)c; in += 2;
        } else out[n++] = *in;
    }
    out[n] = 0;
}

/* ---- export HTML ---- */
static FILE *hx;
static int hstyle, hlink = -1, hpre, ldepth, nseen;
static char ltag[10][3], **seen;

static int is_web(const char *u);
static void esc(const char *a, const char *b) {
    for (; a < b; a++)
        if (*a == '<') fputs("&lt;", hx); else if (*a == '>') fputs("&gt;", hx);
        else if (*a == '&') fputs("&amp;", hx); else if (*a == '"') fputs("&quot;", hx);
        else fputc(*a, hx);
}
/* seules les adresses web et relatives sont exportées (pas de javascript:) */
static void href(const char *u, int n) {
    char t[PATHLEN], a[256], d[256];
    if (n >= PATHLEN) n = PATHLEN - 1;
    memcpy(t, u, n); t[n] = 0;
    if (*t == '#') { decode(t + 1, d, sizeof d); norm(d, a, sizeof a); fputc('#', hx); esc(a, a + strlen(a)); }
    else if (strchr(t, ':') && !is_web(t)) fputc('#', hx);
    else esc(t, t + n);
}
static void htags(int style, int link) {
    if (style == hstyle && link == hlink) return;
    if (hstyle & MONO) fputs("</code>", hx);
    if (hstyle & ITAL) fputs("</em>", hx);
    if (hstyle & BOLD) fputs("</strong>", hx);
    if (hlink >= 0) fputs("</a>", hx);
    if (link >= 0) { fputs("<a href=\"", hx); href(links[link].s, links[link].n); fputs("\">", hx); }
    if (style & BOLD) fputs("<strong>", hx);
    if (style & ITAL) fputs("<em>", hx);
    if (style & MONO) fputs("<code>", hx);
    hstyle = style; hlink = link;
}
static void hid(const char *title) {
    char a[280];
    int i, k = 0;
    norm(title, a, 256);
    for (i = 0; i < nseen; i++) if (!strcmp(seen[i], a)) k++;
    seen = (char **)grow(seen, (nseen + 1) * sizeof *seen);
    seen[nseen++] = dupn(a, strlen(a));
    if (k) sprintf(a + strlen(a), "%d", k);
    fputs(" id=\"", hx); esc(a, a + strlen(a)); fputc('"', hx);
}
/* ferme le code et les listes ouverts */
static void hclose(int keep_depth) {
    if (hpre) { fputs("</code></pre>\n", hx); hpre = 0; }
    while (ldepth > keep_depth) fprintf(hx, "</li></%s>\n", ltag[--ldepth]);
}

/* ---- mise en forme en ligne ---- */
static int space_pending;

static void flush(const char *a, const char *b, int style, int link) {
    if (hx) { if (a < b) { htags(style, link); esc(a, b); } return; }
    while (a < b) {
        const char *w;
        if (isspace((unsigned char)*a)) { space_pending = 1; a++; continue; }
        for (w = a; a < b && !isspace((unsigned char)*a); a++) ;
        ui_word(w, (int)(a - w), style, link, space_pending);
        space_pending = 0;
    }
}

static void inline_md(const char *s, const char *end, int style, int link) {
    const char *p = s, *start = s, *q, *r;
    while (p < end) {
        if (*p == '\\' && p + 1 < end && ispunct((unsigned char)p[1])) {
            flush(start, p, style, link);
            start = p + 1; p += 2;
        } else if (*p == '`') {
            for (q = p + 1; q < end && *q != '`'; q++) ;
            if (q == end) { p++; continue; }
            flush(start, p, style, link);
            flush(p + 1, q, style | MONO, link);
            start = p = q + 1;
        } else if (*p == '[' || (*p == '!' && p + 1 < end && p[1] == '[')) {
            int img = *p == '!', depth = 1;
            const char *t = p + 1 + img;
            for (q = t; q < end; q++) {
                if (*q == '[') depth++;
                else if (*q == ']' && --depth == 0) break;
            }
            if (q + 1 >= end || q[1] != '(') { p++; continue; }
            for (r = q + 2, depth = 1; r < end; r++) {
                if (*r == '(') depth++;
                else if (*r == ')' && --depth == 0) break;
            }
            if (r == end) { p++; continue; }
            flush(start, p, style, link);
            {
                const char *u = q + 2, *ue;
                int id;
                if (u < r && *u == '<') { u++; for (ue = u; ue < r && *ue != '>'; ue++) ; }
                else for (ue = u; ue < r && (*ue != ' ' || *u == '#'); ue++) ;   /* ignore le "titre" */
                if (img && hx) {
                    htags(style, link);
                    fputs("<img src=\"", hx); href(u, (int)(ue - u));
                    fputs("\" alt=\"", hx); esc(t, q); fputs("\">", hx);
                    start = p = r + 1; continue;
                }
                id = addlink(u, ue - u);
                if (img && ui_image(u, (int)(ue - u), link)) { start = p = r + 1; continue; }
                if (img) { static const char tag[] = "[image]"; flush(tag, tag + 7, style, id); }
                inline_md(t, q, style, id);
                if (!hx && ue > u && *u != '#' && (q - t != ue - u || memcmp(t, u, ue - u))) {
                    static const char par[] = "()";
                    space_pending = 1;
                    flush(par, par + 1, style, id);
                    flush(u, ue, style, id);
                    flush(par + 1, par + 2, style, id);
                }
            }
            start = p = r + 1;
        } else if (*p == '<' && (!strncmp(p + 1, "http://", 7) || !strncmp(p + 1, "https://", 8))) {
            for (q = p; q < end && *q != '>'; q++) ;
            if (q == end) { p++; continue; }
            flush(start, p, style, link);
            flush(p + 1, q, style, addlink(p + 1, q - p - 1));
            start = p = q + 1;
        } else if (*p == '<' && end - p > 3 && (!strncmp(p, "<a ", 3) || !strncmp(p, "</a>", 4))) {
            for (q = p; q < end && *q != '>'; q++) ;
            if (q == end) { p++; continue; }
            flush(start, p, style, link);
            for (r = p; r + 5 < q; r++)
                if (!strncmp(r, "id=\"", 4) || !strncmp(r, "name=\"", 6)) {
                    char *v = strchr((char *)r, '"') + 1, *e = strchr(v, '"');
                    if (e && e < q) {
                        *e = 0;
                        if (hx) { fputs("<a", hx); hid(v); fputs("></a>", hx); }
                        else ui_anchor(v);
                    }
                    break;
                }
            start = p = q + 1;
        } else if (*p == '*' || *p == '_') {
            int n = (p + 1 < end && p[1] == *p) ? 2 : 1;
            int bit = n == 2 ? BOLD : ITAL;
            /* un _ au milieu d'un mot (mon_fichier) reste littéral */
            if (*p == '_' && p > s && p + n < end && isalnum((unsigned char)p[-1])
                && isalnum((unsigned char)p[n])) { p += n; continue; }
            if (!(style & bit)) {      /* ouvrir seulement s'il existe une fermeture */
                for (q = p + n; q < end; q++)
                    if (*q == *p && (n == 1 || q[1] == *p)) break;
                if (q >= end || isspace((unsigned char)p[n])) { p += n; continue; }
            }
            flush(start, p, style, link);
            style ^= bit;
            start = p += n;
        } else p++;
    }
    flush(start, end, style, link);
}

static void hemit(int type, int level, const char *t, size_t n) {
    const char *end = t + n;
    if (type == CODE) {
        if (!hpre) { hclose(0); fputs("<pre><code>", hx); hpre = 1; }
        esc(t, end); fputc('\n', hx);
        return;
    }
    if (type == ITEM) {
        int depth = level < 0 ? -level - 1 : level;
        const char *tag = level < 0 ? "ol" : "ul";
        if (depth > 8) depth = 8;
        hclose(depth + 1);
        if (ldepth == depth + 1) fputs("</li>\n<li>", hx);
        while (ldepth < depth + 1) { strcpy(ltag[ldepth++], tag); fprintf(hx, "<%s>\n<li>", tag); }
        if (level < 0) { while (t < end && isdigit((unsigned char)*t)) t++; if (t < end) t++; }
        inline_md(t, end, 0, -1); htags(0, -1);
        return;
    }
    hclose(0);
    if (type == HEAD) { fprintf(hx, "<h%d", level); hid(t); fputc('>', hx); }
    else fputs(type == QUOTE ? "<blockquote><p>" : "<p>", hx);
    inline_md(t, end, 0, -1); htags(0, -1);
    if (type == HEAD) fprintf(hx, "</h%d>\n", level);
    else fputs(type == QUOTE ? "</p></blockquote>\n" : "</p>\n", hx);
}

static void emit(int type, int level, const char *t, size_t n) {
    if (hx) { hemit(type, level, t, n); return; }
    ui_block(type, level);
    space_pending = 0;
    if (type == CODE) ui_word(t, (int)n, MONO, -1, 0);
    else {
        if (type == HEAD) ui_anchor(t);
        inline_md(t, t + n, type == HEAD ? BOLD : 0, -1);
    }
}

/* ---- tableaux ---- */
#define COLS 16
static int cells(const char *s, const char **a, const char **b) {
    const char *e = s + strcspn(s, "\r\n"), *p, *start;
    int n = 0, code = 0;
    while (s < e && isspace((unsigned char)*s)) s++;
    if (s < e && *s == '|') s++;
    for (p = start = s; p <= e && n < COLS; p++) {
        if (p < e && *p == '\\') { p++; continue; }
        if (p < e && *p == '`') code = !code;
        if (p >= e || (*p == '|' && !code)) {
            const char *x = start, *y = p > e ? e : p;
            while (x < y && isspace((unsigned char)*x)) x++;
            while (y > x && isspace((unsigned char)y[-1])) y--;
            if (p < e || x < y) { a[n] = x; b[n++] = y; }
            start = p + 1;
        }
    }
    return n;
}
static int separator(const char *s) {
    size_t n = strcspn(s, "\r\n");
    return strspn(s, "|-: \t") >= n && memchr(s, '-', n) && memchr(s, '|', n);
}
static int has_pipe(const char *s) { return s && memchr(s, '|', strcspn(s, "\n")) != NULL; }

static char *table(char *first) {
    const char *a[COLS], *b[COLS];
    int w[COLS] = {0}, ncols = 0, i, n, row;
    char *l, *nl;
    for (l = first; has_pipe(l); l = nl ? nl + 1 : NULL) {
        nl = strchr(l, '\n');
        if (separator(l)) continue;
        n = cells(l, a, b);
        if (n > ncols) ncols = n;
        for (i = 0; i < n; i++) if (b[i] - a[i] > w[i]) w[i] = (int)(b[i] - a[i]);
    }
    if (hx) { hclose(0); fputs("<table>\n", hx); } else ui_table(w, ncols);
    for (l = first, row = 0; has_pipe(l); l = nl ? nl + 1 : NULL) {
        nl = strchr(l, '\n');
        if (separator(l)) continue;
        n = cells(l, a, b);
        if (hx) fputs("<tr>", hx);
        for (i = 0; i < n; i++) {
            if (hx) fputs(row ? "<td>" : "<th>", hx); else ui_cell(i);
            space_pending = 0;
            inline_md(a[i], b[i], row || hx ? 0 : BOLD, -1);
            if (hx) { htags(0, -1); fputs(row ? "</td>" : "</th>", hx); }
        }
        if (hx) fputs("</tr>\n", hx); else ui_row();
        row++;
    }
    if (hx) fputs("</table>\n", hx); else ui_table_end();
    return l;
}

static void parse(char *src) {
    char *line = src, *next, *para = NULL;
    size_t plen = 0;
    int fence = 0, ptype = PARA, plevel = 0;
#define END_PARA() do { if (plen) emit(ptype, plevel, para, plen); plen = 0; } while (0)
    for (; line && *line; line = next) {
        char *s, *m;
        size_t n;
        int ind, level, type;
        next = strchr(line, '\n');
        for (s = line; *s == ' ' || *s == '\t'; s++) ;
        if (!fence && (s - line < 4 || plen) && has_pipe(s)
            && (*s == '|' || (next && separator(next + 1)))) {
            END_PARA();
            next = table(line);
            continue;
        }
        if (next) *next++ = 0;
        n = strlen(line);
        if (n && line[n - 1] == '\r') line[--n] = 0;
        for (s = line; *s == ' ' || *s == '\t'; s++) ;
        ind = (int)(s - line);
        if (!strncmp(s, "```", 3) || !strncmp(s, "~~~", 3)) { END_PARA(); fence = !fence; continue; }
        if (fence || (ind >= 4 && !plen) ) { END_PARA(); emit(CODE, 0, line, n); continue; }
        if (!*s) { END_PARA(); continue; }
        if (plen && ptype == PARA && (*s == '=' || *s == '-') && strspn(s, *s == '=' ? "= " : "- ") == strlen(s)) {
            para[plen] = 0;
            emit(HEAD, *s == '=' ? 1 : 2, para, plen);
            plen = 0; continue;
        }
        for (level = 0; s[level] == '#'; level++) ;
        if (level && level <= 6 && s[level] == ' ') {
            END_PARA();
            emit(HEAD, level, s + level + 1, strlen(s + level + 1));
            continue;
        }
        if (strlen(s) >= 3 && strchr("-*_", *s) && strspn(s, *s == '-' ? "- " : *s == '*' ? "* " : "_ ") == strlen(s)) {
            END_PARA(); if (hx) { hclose(0); fputs("<hr>\n", hx); } else ui_block(RULE, 0); continue;
        }
        type = PARA; level = 0;
        for (m = s; isdigit((unsigned char)*m); m++) ;
        if (strchr("-*+", *s) && s[1] == ' ') { type = ITEM; level = ind / 2; s += 2; }
        else if (m > s && (*m == '.' || *m == ')') && m[1] == ' ') { type = ITEM; level = ind / 2; }
        else if (*s == '>') { type = QUOTE; s++; if (*s == ' ') s++; }
        if (type == ITEM || (type == QUOTE && ptype != QUOTE)) END_PARA();
        if (!plen) {
            ptype = type; plevel = level;
            if (type == ITEM && isdigit((unsigned char)*s)) plevel = -level - 1;  /* pas de puce */
        }
        n = strlen(s);
        if (plen) para[plen++] = ' ';
        else para = s;
        memmove(para + plen, s, n);
        plen += n;
    }
    END_PARA();
}

static char *readfile(const char *path) {
    FILE *f = fopen(path, "rb");
    long n;
    char *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    if (n < 0 || n > 8L * 1024 * 1024) { fclose(f); return NULL; }
    b = (char *)grow(NULL, n + 1);
    b[fread(b, 1, n, f)] = 0;
    fclose(f);
    return b;
}

static int is_text(const char *p) {
    const char *e = strrchr(p, '.');
    char x[12];
    int i;
    if (!e || strlen(e) > 10) return 0;
    for (i = 0; e[i]; i++) x[i] = (char)tolower((unsigned char)e[i]);
    x[i] = 0;
    return !strcmp(x, ".md") || !strcmp(x, ".markdown") || !strcmp(x, ".txt");
}

static int export_html(const char *in, const char *outpath) {
    char *b = readfile(in), def[PATHLEN + 8], *dot;
    if (!b) return 0;
    if (!outpath) {
        strcpy(def, in);
        dot = strrchr(def, '.');
        if (dot && !strpbrk(dot, "/\\")) *dot = 0;
        strcat(def, ".html");
        outpath = def;
    }
    if (!strcmp(in, outpath) || !(hx = fopen(outpath, "wb"))) { free(b); return 0; }
    fputs("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>", hx);
    esc(in, in + strlen(in));
    fputs("</title><style>\n"
        "body{font:16px/1.5 -apple-system,'Segoe UI',Helvetica,Arial,sans-serif;color:#1f2328;max-width:916px;margin:0 auto;padding:32px}\n"
        "a{color:#0969da}h1,h2,h3,h4,h5,h6{line-height:1.25;margin:24px 0 16px}\n"
        "h1,h2{border-bottom:1px solid #d0d7de;padding-bottom:.3em}\n"
        "code{font:85% Consolas,'Lucida Console',monospace;background:#f6f8fa;padding:.2em .4em;border-radius:6px}\n"
        "pre{background:#f6f8fa;padding:16px;overflow:auto;border-radius:6px}pre code{padding:0}\n"
        "blockquote{margin:0 0 16px;padding:0 1em;color:#59636e;border-left:4px solid #d0d7de}\n"
        "table{border-collapse:collapse}td,th{border:1px solid #d0d7de;padding:6px 13px}\n"
        "tr:nth-child(2n){background:#f6f8fa}th{background:#f6f8fa}hr{border:0;border-top:2px solid #d0d7de}img{max-width:100%}\n"
        "</style></head><body>\n", hx);
    nlinks = 0; hstyle = 0; hlink = -1;
    parse(strncmp(b, "\xEF\xBB\xBF", 3) ? b : b + 3);
    hclose(0);
    fputs("</body></html>\n", hx);
    while (nseen) free(seen[--nseen]);
    free(b);
    b = ferror(hx) ? NULL : (char *)hx;
    if (fclose(hx)) b = NULL;
    hx = NULL;
    return b != NULL;
}
static int is_export(const char *a) { return !strcmp(a, "-e") || !strcmp(a, "--export"); }

static int is_web(const char *u) {
    return !strncmp(u, "http://", 7) || !strncmp(u, "https://", 8) || !strncmp(u, "mailto:", 7);
}

/* Lien local -> chemin + ancre. Refuse les chemins réseau et les fichiers non texte. */
static int resolve(const char *url, char *path, char *anchor) {
    char rel[PATHLEN], *h, *a, *b;
    size_t dir;
    if (strlen(url) >= PATHLEN / 2) return 0;
    decode(url, rel, sizeof rel);
    anchor[0] = 0;
    h = strchr(rel, '#');
    if (h) { *h++ = 0; strncat(anchor, h, 255); }
    if (!*rel) { strcpy(path, curfile); return 1; }
    if (((rel[0] == '/' || rel[0] == '\\') && (rel[1] == '/' || rel[1] == '\\')) || !is_text(rel)) return 0;
    a = strrchr(curfile, '/'); b = strrchr(curfile, '\\');
    if (b > a || !a) a = b;
    dir = (a && rel[0] != '/' && rel[0] != '\\' && !strchr(rel, ':')) ? (size_t)(a - curfile + 1) : 0;
    if (dir + strlen(rel) >= PATHLEN) return 0;
    memcpy(path, curfile, dir);
    strcpy(path + dir, rel);
    return 1;
}

#ifndef GUI
static void freedoc(void) {
    nlinks = 0;
}
#endif

#define HMAX 32
static char *history[HMAX];
static int nhist;
static void push_history(const char *p) {
    if (nhist == HMAX) { free(history[0]); memmove(history, history + 1, (--nhist) * sizeof *history); }
    history[nhist++] = dupn(p, strlen(p));
}
static void pop_history(void) { free(history[--nhist]); }

static void link_copy(int i, char *out) {
    int n = links[i].n < PATHLEN - 1 ? links[i].n : PATHLEN - 1;
    memcpy(out, links[i].s, n); out[n] = 0;
}

#ifdef GUI
/* =================== interface Windows =================== */
#define WMAX 512
/* 20 octets par mot sur 32 bits ; le texte n'est jamais dupliqué */
typedef struct { const char *s; int y; short x, w, link; unsigned short n; unsigned char style, size; } Item;
typedef struct { const char *title; int y; } Anchor;
static Item *items;
static Anchor *anchors;
static int nitems, capitems, nanchors, capanchors;
static int cx, cy, lineh, left, right, width, size, scrolly, total;
static int colx[COLS + 1], rowy, rowmax;
static HFONT fonts[2][4][12];
static HDC mdc;
static char face[LF_FACESIZE] = "Arial";
static int basepx = 16, ncol, nrow, bg, ml, mr, prevtype = -1, prevlevel, top;
static int px(int sz) { return basepx * (sz == 2 ? 32 : sz == 1 ? 24 : sz == 3 ? 20 : 16) / 16; }
static int lh(int sz) { return px(sz) * 3 / 2; }
static HWND win;
static char *doc;

static HFONT font(int style, int sz) {
    int m = (style & MONO) != 0, k = style & 3;
    HFONT *f = &fonts[m][sz][k + (style & 8)];
    if (!*f) *f = CreateFontA(-px(sz), 0, 0, 0,
        k & BOLD ? FW_BOLD : FW_NORMAL, (k & ITAL) != 0, (style & 8) != 0, 0,
        DEFAULT_CHARSET, 0, 0, 5 /* ClearType */, 0, m ? "Lucida Console" : face);
    return *f;
}

static int wide(const char *s, int n, WCHAR *w) {
    int len;
    if (n > WMAX) n = WMAX;
    len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, n, w, WMAX);
    return len || !n ? len : MultiByteToWideChar(CP_ACP, 0, s, n, w, WMAX);
}

static int measure(const char *s, int n) {
    WCHAR w[WMAX];
    SIZE sz;
    GetTextExtentPoint32W(mdc, w, wide(s, n, w), &sz);
    return sz.cx;
}

static void put(const char *s, int n, int w, int style, int link) {
    Item *it;
    if (nitems == capitems) items = (Item *)grow(items, (capitems = capitems * 2 + 64) * sizeof *items);
    it = &items[nitems++];
    it->s = s; it->n = (unsigned short)n; it->x = (short)cx; it->y = cy; it->w = (short)w;
    it->style = (unsigned char)style; it->size = (unsigned char)size; it->link = (short)link;
}
static void newline(void) { cy += lineh; cx = left; }
/* rectangle plein : size 0 = trait, 1 = fond gris */
static void fill(int x, int y, int w, int h, int kind) {
    put(NULL, h, w, 0, -1);
    items[nitems - 1].x = (short)x; items[nitems - 1].y = y; items[nitems - 1].size = (unsigned char)kind;
}

typedef struct { const char *s; int n, y0, y1, first; } Code;
static Code *codes;
static int ncodes, capcodes, newcode;
typedef int (WINAPI *Fn1)(void *);
static int (WINAPI *gStart)(ULONG_PTR *, const void *, void *);
static int (WINAPI *gLoad)(const WCHAR *, void **);
static int (WINAPI *gW)(void *, UINT *), (WINAPI *gH)(void *, UINT *);
static int (WINAPI *gFrom)(HDC, void **);
static int (WINAPI *gDraw)(void *, void *, int, int, int, int);
static Fn1 gDel, gFree;
static void *imgs[64];
static int nimgs;

static int gdip(void) {
    static int state;
    struct { UINT32 v; void *cb; BOOL a, b; } in = { 1, 0, 0, 0 };
    ULONG_PTR tok;
    HMODULE d;
    if (state) return state > 0;
    state = -1;
    d = LoadLibraryA("gdiplus.dll");
    if (!d) return 0;
#define F(v, name) *(FARPROC *)&v = GetProcAddress(d, name); if (!v) return 0
    F(gStart, "GdiplusStartup"); F(gLoad, "GdipLoadImageFromFile");
    F(gW, "GdipGetImageWidth"); F(gH, "GdipGetImageHeight");
    F(gFrom, "GdipCreateFromHDC"); F(gDraw, "GdipDrawImageRectI");
    F(gDel, "GdipDeleteGraphics"); F(gFree, "GdipDisposeImage");
    if (gStart(&tok, &in, NULL)) return 0;
    state = 1;
    return 1;
}
static void draw_image(HDC dc, int i, int x, int y, int w, int h) {
    void *g;
    if (!gFrom(dc, &g)) { gDraw(g, imgs[i], x, y, w, h); gDel(g); }
}

static void ui_block(int type, int level) {
    int depth = level < 0 ? -level - 1 : level, gap;
    if (prevtype >= 0) {
        cy += lineh;
        if (prevtype == QUOTE) fill(ml, top, 4, cy - top, 0);
        if (prevtype == CODE && type != CODE) { fill(ml, cy, mr - ml, 10, 1); cy += 10; }
        if (prevtype == HEAD && prevlevel <= 2) { fill(ml, cy + 6, mr - ml, 1, 0); cy += 8; }
        gap = prevtype == CODE && type == CODE ? 0 : prevtype == ITEM && type == ITEM ? 4 : type == HEAD ? 24 : 16;
        cy += gap;
    }
    size = type == HEAD ? (level == 1 ? 2 : level == 2 ? 1 : level == 3 ? 3 : 0) : 0;
    lineh = type == CODE ? basepx * 5 / 4 : lh(size);
    right = type == CODE ? mr - 16 : mr;
    left = ml + (type == ITEM ? 32 + (depth > 8 ? 8 : depth) * 28 : type == QUOTE || type == CODE ? 16 : 0);
    cx = left;
    if (type == CODE) {
        if (prevtype != CODE) {
            SIZE z;
            int x = cx;
            fill(ml, cy, mr - ml, 26, 1);
            SelectObject(mdc, font(16, 0));
            GetTextExtentPoint32W(mdc, L"Copier", 6, &z);
            cx = mr - z.cx - 8; put("Copier", 6, z.cx, 16, -2);
            cx = x; cy += 26; newcode = 1;
        }
        fill(ml, cy, mr - ml, lineh, 1);
    }
    if (type == ITEM) {
        if (level >= 0) { cx -= 18; put("\xE2\x80\xA2", 3, 8, 0, -1); cx = left; }
    }
    top = cy; prevtype = type; prevlevel = level;
    if (type == RULE) fill(ml, cy + 8, mr - ml, 4, 0);
}

static void ui_word(const char *s, int n, int style, int link, int space) {
    int k, w;
    if (prevtype == CODE) {
        if (ncodes == capcodes) codes = (Code *)grow(codes, (capcodes = capcodes * 2 + 32) * sizeof *codes);
        codes[ncodes].s = s; codes[ncodes].n = n; codes[ncodes].first = newcode;
        codes[ncodes].y0 = cy; codes[ncodes++].y1 = cy + lineh;
        newcode = 0;
    }
    if (link >= 0) style |= 8;
    if (prevtype == QUOTE) style |= 16;
    SelectObject(mdc, font(style, size));
    if (space && cx > left) cx += measure(" ", 1);
    if (cx > left && cx + measure(s, n) > right) newline();
    while (n > 0) {                        /* coupe les mots trop longs */
        k = n > WMAX ? WMAX : n;
        while ((w = measure(s, k)) > right - cx || (k < n && (s[k] & 0xC0) == 0x80)) {
            if (k <= 4) break;
            k--;
        }
        if ((style & MONO) && prevtype != CODE) fill(cx - 3, cy + 2, w + 6, lineh - 4, 1);
        put(s, k, w, style, link);
        cx += w; s += k; n -= k;
        if (n) { newline(); if (prevtype == CODE) fill(ml, cy, mr - ml, lineh, 1); }
    }
}

/* ---- outils externes : curl (images web), rsvg-convert ou resvg (SVG) ---- */
static int webimg;                         /* desactive par defaut */
static struct { unsigned long key; int ok; } cache[64];
static int ncache;

/* cherche a cote du programme puis dans le PATH, jamais dans le dossier du document */
static int find_tool(const WCHAR *name, WCHAR *out) {
    static WCHAR path[32768];
    WCHAR *p;
    if (GetModuleFileNameW(NULL, out, MAX_PATH) && (p = wcsrchr(out, L'\\')) != NULL
        && p - out + wcslen(name) + 2 < MAX_PATH) {
        wcscpy(p + 1, name);
        if (GetFileAttributesW(out) != 0xFFFFFFFF) return 1;
    }
    return GetEnvironmentVariableW(L"PATH", path, 32768) && SearchPathW(path, name, NULL, MAX_PATH, out, NULL);
}
/* lance sans interpreteur de commandes, attend 10 s au plus */
static int run(const WCHAR *exe, WCHAR *cmd) {
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD rc = 1;
    memset(&si, 0, sizeof si); si.cb = sizeof si;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0x08000000 /* sans console */, NULL, NULL, &si, &pi)) return 0;
    if (WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &rc);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return rc == 0;
}
static void temp_name(unsigned long key, const WCHAR *ext, WCHAR *out) {
    WCHAR dir[MAX_PATH];
    if (!GetTempPathW(MAX_PATH - 48, dir)) wcscpy(dir, L".\\");
    wsprintfW(out, L"%smdxp%lu_%08lx.%s", dir, GetCurrentProcessId(), key, ext);
}
static int fetch(const char *url, WCHAR *file) {
    WCHAR exe[MAX_PATH], wurl[PATHLEN], cmd[PATHLEN + 3 * MAX_PATH];
    unsigned long key = 2166136261UL;
    const unsigned char *p;
    int i;
    for (p = (const unsigned char *)url; *p; p++) {
        if (*p <= ' ' || *p == '"' || *p == '\\') return 0;
        key = (key ^ *p) * 16777619UL;
    }
    temp_name(key, L"img", file);
    for (i = 0; i < ncache; i++) if (cache[i].key == key) return cache[i].ok;
    if (ncache == 64 || !find_tool(L"curl.exe", exe) || !MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, PATHLEN)) return 0;
    wsprintfW(cmd, L"curl.exe -f -s -g -L --max-time 8 --max-filesize 5000000 --proto =http,https -o \"%s\" ", file);
    wcscat(cmd, L"\""); wcscat(cmd, wurl); wcscat(cmd, L"\"");   /* wsprintf est limite a 1024 */
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    cache[ncache].key = key;
    return cache[ncache++].ok = run(exe, cmd);
}
/* detecte le SVG par le contenu (les badges n'ont pas d'extension) et le convertit */
static int svg_to_png(WCHAR *file) {
    char head[1025];
    WCHAR exe[MAX_PATH], png[MAX_PATH], cmd[PATHLEN * 2 + 3 * MAX_PATH];
    unsigned long key = 0;
    size_t n;
    const WCHAR *p;
    FILE *f = _wfopen(file, L"rb");
    if (!f) return 0;
    n = fread(head, 1, 1024, f); head[n] = 0;
    fclose(f);
    if (!strstr(head, "<svg")) return 1;
    for (p = file; *p; p++) key = key * 31 + *p;
    temp_name(key, L"png", png);
    if (GetFileAttributesW(png) == 0xFFFFFFFF) {
        if (find_tool(L"rsvg-convert.exe", exe)) {
            wcscpy(cmd, L"rsvg-convert.exe -o \""); wcscat(cmd, png); wcscat(cmd, L"\" \""); wcscat(cmd, file);
        } else if (find_tool(L"resvg.exe", exe)) {
            wcscpy(cmd, L"resvg.exe \""); wcscat(cmd, file); wcscat(cmd, L"\" \""); wcscat(cmd, png);
        } else return 0;
        wcscat(cmd, L"\"");
        if (!run(exe, cmd)) return 0;
    }
    wcscpy(file, png);
    return 1;
}
static void clean_temp(void) {
    WCHAR pat[MAX_PATH], dir[MAX_PATH];
    WIN32_FIND_DATAW d;
    HANDLE h;
    while (nimgs) gFree(imgs[--nimgs]);
    if (!GetTempPathW(MAX_PATH - 48, dir)) return;
    wsprintfW(pat, L"%smdxp%lu_*", dir, GetCurrentProcessId());
    h = FindFirstFileW(pat, &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcslen(dir) + wcslen(d.cFileName) < MAX_PATH) { wcscpy(pat, dir); wcscat(pat, d.cFileName); DeleteFileW(pat); }
    } while (FindNextFileW(h, &d));
    FindClose(h);
}

static int ui_image(const char *url, int n, int link) {
    char u[PATHLEN], rel[PATHLEN], *a, *b;
    WCHAR w[PATHLEN * 2];
    void *im;
    UINT iw, ih;
    int dir = 0, max = right - left, h;
    if (nimgs == 64 || n >= PATHLEN / 2 || !gdip()) return 0;
    memcpy(u, url, n); u[n] = 0;
    decode(u, rel, sizeof rel);
    if (!strncmp(u, "http://", 7) || !strncmp(u, "https://", 8)) {
        if (!webimg || !fetch(u, w)) return 0;
    } else {
        /* sinon fichier local : ni autre protocole, ni chemin reseau */
        if (strstr(rel, "://") || ((*rel == '/' || *rel == '\\') && (rel[1] == '/' || rel[1] == '\\'))) return 0;
        a = strrchr(curfile, '/'); b = strrchr(curfile, '\\');
        if (b > a || !a) a = b;
        if (a && !strchr(rel, ':') && *rel != '/' && *rel != '\\')
            dir = MultiByteToWideChar(CP_ACP, 0, curfile, (int)(a - curfile + 1), w, PATHLEN);
        if (!MultiByteToWideChar(CP_UTF8, 0, rel, -1, w + dir, PATHLEN)) return 0;
    }
    if (!svg_to_png(w)) return 0;
    if (gLoad(w, &im)) return 0;
    if (gW(im, &iw) || gH(im, &ih) || !iw || !ih) { gFree(im); return 0; }
    if (cx > left) newline();
    h = (int)ih;
    if ((int)iw > max) { h = (int)((double)ih * max / iw); iw = max; }
    if (h > 1000) { iw = (UINT)((double)iw * 1000 / h); h = 1000; }
    imgs[nimgs] = im;
    put(NULL, h, (int)iw, nimgs++, link);
    items[nitems - 1].size = 2;
    cy += h; cx = left;
    return 1;
}

static void ui_anchor(const char *title) {
    if (nanchors == capanchors) anchors = (Anchor *)grow(anchors, (capanchors += 16) * sizeof *anchors);
    anchors[nanchors].title = title; anchors[nanchors++].y = cy;
}

static void setscroll(int y) {
    SCROLLINFO si;
    RECT r;
    GetClientRect(win, &r);
    if (y > total - r.bottom) y = total - r.bottom;
    scrolly = y < 0 ? 0 : y;
    si.cbSize = sizeof si; si.fMask = SIF_ALL;
    si.nMin = 0; si.nMax = total; si.nPage = r.bottom; si.nPos = scrolly;
    SetScrollInfo(win, SB_VERT, &si, TRUE);
    InvalidateRect(win, NULL, TRUE);
}

static void layout(void);
static void ui_table(const int *chars, int ncols) {
    int i, sum = 0, avail = mr - ml - 1, w[COLS];
    ui_block(PARA, 0); prevtype = -1;
    for (i = 0; i < ncols; i++) sum += w[i] = chars[i] * basepx * 6 / 10 + 28;
    colx[0] = ml;
    for (i = 0; i < ncols; i++)
        colx[i + 1] = colx[i] + (sum > avail ? (int)((double)w[i] * avail / sum) : w[i]);
    ncol = ncols; nrow = 0;
    rowy = cy;
    fill(ml, rowy, colx[ncol] - ml + 1, 1, 0);
    bg = nitems; fill(ml + 1, rowy + 1, colx[ncol] - ml - 1, 0, 1);
    rowmax = rowy + 6;
}
static void ui_cell(int col) {
    if (cy > rowmax) rowmax = cy;
    cy = rowy + 6; cx = left = colx[col] + 12; right = colx[col + 1] - 8;
}
static void ui_row(void) {
    int i, h;
    if (cy > rowmax) rowmax = cy;
    h = rowmax + lineh + 6 - rowy;
    /* en-tete et une ligne sur deux en gris, comme sur GitHub */
    if (nrow == 0 || nrow % 2 == 0) items[bg].n = (unsigned short)(h - 1);
    for (i = 0; i <= ncol; i++) fill(colx[i], rowy, 1, h, 0);
    rowy += h; nrow++;
    fill(ml, rowy, colx[ncol] - ml + 1, 1, 0);
    bg = nitems; fill(ml + 1, rowy + 1, colx[ncol] - ml - 1, 0, 1);
    rowmax = rowy + 6;
}
static void ui_table_end(void) { cy = rowy - lineh; prevtype = PARA; }

static int build(int w) {
    char *b = readfile(curfile);           /* relu a chaque mise en page */
    if (!b) return 0;
    free(doc); doc = b;
    while (nimgs) gFree(imgs[--nimgs]);
    nitems = nanchors = nlinks = ncodes = 0;
    width = w;
    ml = width > 980 ? (width - 980) / 2 + 32 : 24;
    mr = width - ml;
    cx = ml; cy = 24; lineh = lh(0); prevtype = -1;
    mdc = GetDC(win);
    parse(strncmp(b, "\xEF\xBB\xBF", 3) ? b : b + 3);
    if (prevtype >= 0) ui_block(PARA, 0);
    ReleaseDC(win, mdc);
    total = cy + lineh + 20;
    return 1;
}
static void layout(void) {
    RECT r;
    if (!*curfile) return;
    GetClientRect(win, &r);
    if (build(r.right < 100 ? 100 : r.right > 30000 ? 30000 : r.right)) setscroll(scrolly);
}

/* ---- copie du code ---- */
static void copy_code(int y) {
    int i, j, k, len = 0, n;
    HGLOBAL g;
    WCHAR *out;
    for (i = 0; i < ncodes && !(y >= codes[i].y0 - 26 && y < codes[i].y1); i++) ;
    if (i == ncodes) return;
    while (i && !codes[i].first) i--;
    for (j = i; j < ncodes && (j == i || !codes[j].first); j++) len += codes[j].n + 2;
    g = GlobalAlloc(GMEM_MOVEABLE, (len + 1) * sizeof(WCHAR));
    if (!g) return;
    out = (WCHAR *)GlobalLock(g);
    for (k = i, n = 0; k < j; k++) {
        int got = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, codes[k].s, codes[k].n, out + n, len - n);
        if (!got && codes[k].n) got = MultiByteToWideChar(CP_ACP, 0, codes[k].s, codes[k].n, out + n, len - n);
        n += got; out[n++] = '\r'; out[n++] = '\n';
    }
    out[n] = 0;
    GlobalUnlock(g);
    if (OpenClipboard(win)) { EmptyClipboard(); if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g); CloseClipboard(); }
    else GlobalFree(g);
}

/* ---- export PDF : A4, polices standard Helvetica et Courier ---- */
#define PH 1043
static void pdf_image(FILE *f, Item *it) {
    BITMAPINFO bi;
    unsigned char *bits, *p;
    int w = it->w, h = it->n, x, y, row = (w * 3 + 3) & ~3;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 24;
    bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    fprintf(f, "<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceRGB /BitsPerComponent 8 /Length %d >>\nstream\n",
        w, h, bm ? w * h * 3 : 0);
    if (bm) {
        SelectObject(dc, bm);
        memset(bits, 255, (size_t)row * h);
        draw_image(dc, it->style, 0, 0, w, h);
        GdiFlush();
        for (y = 0; y < h; y++)
            for (p = bits + (size_t)row * y, x = 0; x < w; x++, p += 3) { fputc(p[2], f); fputc(p[1], f); fputc(p[0], f); }
    }
    fputs("\nendstream", f);
    DeleteDC(dc);
    if (bm) DeleteObject(bm);
}

static void pdf_page(FILE *f, int start, int end) {
    int i, k, n;
    fprintf(f, "q .75 0 0 -.75 0 842 cm 0 40 794 %d re W n\n", end - start);
    for (i = 0; i < nitems; i++) {
        Item *it = &items[i];
        int y = it->y - start + 40, h = it->s ? lh(it->size) : it->n;
        if (it->y >= end || it->y + h <= start || it->link == -2) continue;
        if (!it->s && it->size == 2)
            fprintf(f, "q %d 0 0 %d %d %d cm /I%d Do Q\n", it->w, -h, it->x, y + h, it->style);
        else if (!it->s)
            fprintf(f, "%s rg %d %d %d %d re f\n", it->size ? ".965 .973 .98" : ".816 .843 .871", it->x, y, it->w, h);
        else {
            WCHAR w[WMAX];
            char t[WMAX * 2];
            int bold = it->style & BOLD, ital = it->style & ITAL;
            int fnt = it->style & MONO ? (bold ? 6 : 5) : 1 + (bold ? 1 : 0) + (ital ? 2 : 0);
            int base = y + px(it->size);
            const char *col = it->link >= 0 ? ".035 .412 .855" : it->style & 16 ? ".35 .388 .43" : ".12 .137 .157";
            n = WideCharToMultiByte(1252, 0, w, wide(it->s, it->n, w), t, sizeof t, NULL, NULL);
            fprintf(f, "%s rg BT /F%d %d Tf 1 0 0 -1 %d %d Tm (", col, fnt, px(it->size), it->x, base);
            for (k = 0; k < n; k++) {
                if (t[k] == '(' || t[k] == ')' || t[k] == '\\') fputc('\\', f);
                fputc((unsigned char)t[k] < 32 ? ' ' : t[k], f);
            }
            fputs(") Tj ET\n", f);
            if (it->link >= 0) fprintf(f, "%d %d %d 1 re f\n", it->x, base + 2, it->w);
        }
    }
    fputs("Q\n", f);
}

static int export_pdf(const char *path) {
    static const char *names[6] = { "Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique", "Courier", "Courier-Bold" };
    char oldface[LF_FACESIZE];
    int oldpx = basepx, i, j, k, ok = 0, np = 0, start, end, moved, nobj;
    int *breaks = NULL;
    long *off, xref;
    FILE *f;
    strcpy(oldface, face);
    strcpy(face, "Arial"); basepx = 16;       /* memes chasses que Helvetica */
    for (i = 0; i < 2; i++) for (j = 0; j < 4; j++) for (k = 0; k < 12; k++)
        if (fonts[i][j][k]) { DeleteObject(fonts[i][j][k]); fonts[i][j][k] = 0; }
    if (build(794) && (f = fopen(path, "wb")) != NULL) {
        for (start = 0; start < total; start = end) {
            end = start + PH;
            do {                              /* ne coupe ni une ligne ni une image */
                moved = 0;
                for (i = 0; i < nitems; i++) {
                    Item *it = &items[i];
                    int h = it->s ? lh(it->size) : it->size == 2 ? it->n : 0;
                    if (h && it->y > start && it->y < end && it->y + h > end) { end = it->y; moved = 1; }
                }
            } while (moved);
            breaks = (int *)grow(breaks, (np + 2) * sizeof *breaks);
            breaks[np++] = start; breaks[np] = end;
        }
        nobj = 8 + nimgs + np * 3;
        off = (long *)grow(NULL, (nobj + 1) * sizeof *off);
#define OBJ(id) (off[id] = ftell(f), fprintf(f, "%d 0 obj\n", id))
        fputs("%PDF-1.4\n", f);
        OBJ(1); fputs("<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", f);
        OBJ(2); fprintf(f, "<< /Type /Pages /Count %d /Kids [", np);
        for (i = 0; i < np; i++) fprintf(f, "%d 0 R ", 9 + nimgs + i * 3);
        fputs("] >>\nendobj\n", f);
        for (i = 0; i < 6; i++) {
            OBJ(3 + i);
            fprintf(f, "<< /Type /Font /Subtype /Type1 /BaseFont /%s /Encoding /WinAnsiEncoding >>\nendobj\n", names[i]);
        }
        for (i = 0; i < nitems; i++)
            if (!items[i].s && items[i].size == 2) { OBJ(9 + items[i].style); pdf_image(f, &items[i]); fputs("\nendobj\n", f); }
        for (i = 0; i < np; i++) {
            int id = 9 + nimgs + i * 3;
            long a, len;
            OBJ(id);
            fputs("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font <<", f);
            for (j = 0; j < 6; j++) fprintf(f, " /F%d %d 0 R", j + 1, 3 + j);
            fputs(" >> /XObject <<", f);
            for (j = 0; j < nimgs; j++) fprintf(f, " /I%d %d 0 R", j, 9 + j);
            fprintf(f, " >> >> /Contents %d 0 R >>\nendobj\n", id + 1);
            OBJ(id + 1); fprintf(f, "<< /Length %d 0 R >>\nstream\n", id + 2);
            a = ftell(f); pdf_page(f, breaks[i], breaks[i + 1]); len = ftell(f) - a;
            fputs("endstream\nendobj\n", f);
            OBJ(id + 2); fprintf(f, "%ld\nendobj\n", len);
        }
        xref = ftell(f);
        fprintf(f, "xref\n0 %d\n0000000000 65535 f \n", nobj + 1);
        for (i = 1; i <= nobj; i++) fprintf(f, "%010ld 00000 n \n", off[i]);
        fprintf(f, "trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", nobj + 1, xref);
        ok = !ferror(f);
        if (fclose(f)) ok = 0;
        free(off); free(breaks);
    }
    strcpy(face, oldface); basepx = oldpx;
    for (i = 0; i < 2; i++) for (j = 0; j < 4; j++) for (k = 0; k < 12; k++)
        if (fonts[i][j][k]) { DeleteObject(fonts[i][j][k]); fonts[i][j][k] = 0; }
    return ok;
}
static int is_pdf(const char *p) { size_t n = strlen(p); return n > 4 && !lstrcmpiA(p + n - 4, ".pdf"); }

static void choose_font(void) {
    CHOOSEFONTA c;
    LOGFONTA f;
    char num[16];
    int i, j, k;
    memset(&c, 0, sizeof c); memset(&f, 0, sizeof f);
    f.lfHeight = -basepx; f.lfCharSet = DEFAULT_CHARSET;
    strcpy(f.lfFaceName, face);
    c.lStructSize = sizeof c; c.hwndOwner = win; c.lpLogFont = &f;
    c.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_FORCEFONTEXIST;
    if (!ChooseFontA(&c)) return;
    strcpy(face, f.lfFaceName);
    basepx = f.lfHeight < 0 ? -f.lfHeight : f.lfHeight;
    if (basepx < 8) basepx = 8;
    if (basepx > 48) basepx = 48;
    WriteProfileStringA("markdownXP", "police", face);
    sprintf(num, "%d", basepx);
    WriteProfileStringA("markdownXP", "taille", num);
    for (i = 0; i < 2; i++) for (j = 0; j < 4; j++) for (k = 0; k < 12; k++)
        if (fonts[i][j][k]) { DeleteObject(fonts[i][j][k]); fonts[i][j][k] = 0; }
    layout();
}

static void jump(const char *a) {
    int i, dup = 0;
    for (i = 0; i < nanchors; i++)
        if (anchor_match(anchors[i].title, a, &dup)) { setscroll(anchors[i].y - 8); return; }
}

static int load(const char *path, const char *anchor) {
    char full[PATHLEN], *name;
    FILE *f;
    if (!GetFullPathNameA(path, PATHLEN, full, &name)) return 0;
    f = fopen(full, "rb");
    if (!f) { MessageBoxA(win, full, "Impossible d'ouvrir", MB_ICONWARNING); return 0; }
    fclose(f);
    strcpy(curfile, full);
    scrolly = 0;
    SetWindowTextA(win, curfile);
    layout();
    if (*anchor) jump(anchor);
    return 1;
}

static void open_file(const char *path) {
    char old[PATHLEN];
    strcpy(old, curfile);
    if (load(path, "") && *old) push_history(old);
}

static void back(void) {
    if (nhist && load(history[nhist - 1], "")) pop_history();
}

static void follow(const char *url) {
    char path[PATHLEN], anchor[256], old[PATHLEN], local[PATHLEN];
    WCHAR w[PATHLEN];
    int n;
    if (is_web(url)) { ShellExecuteA(win, "open", url, NULL, NULL, SW_SHOWNORMAL); return; }
    {
        char file[PATHLEN], frag[256], *h;
        strcpy(file, url);
        frag[0] = 0;
        h = strchr(file, '#');
        if (h) { *h++ = 0; decode(h, frag, sizeof frag); }
        n = MultiByteToWideChar(CP_UTF8, 0, file, -1, w, PATHLEN);
        if (!n || !WideCharToMultiByte(CP_ACP, 0, w, -1, local, PATHLEN, NULL, NULL)) return;
        if (!resolve(local, path, anchor)) { MessageBoxA(win, local, "Lien non pris en charge", MB_OK); return; }
        strcpy(anchor, frag);
    }
    if (!strcmp(path, curfile)) { jump(anchor); return; }
    strcpy(old, curfile);
    if (load(path, anchor)) push_history(old);
}

static void open_dialog(void) {
    OPENFILENAMEA o;
    char f[PATHLEN] = "";
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = win;
    o.lpstrFilter = "Markdown\0*.md;*.markdown;*.txt\0Tous\0*.*\0";
    o.lpstrFile = f; o.nMaxFile = PATHLEN;
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&o)) open_file(f);
}

static void export_dialog(void) {
    OPENFILENAMEA o;
    char f[PATHLEN], *dot;
    if (!*curfile) return;
    strcpy(f, curfile);
    dot = strrchr(f, '.');
    if (dot && !strchr(dot, '\\')) *dot = 0;
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o; o.hwndOwner = win;
    o.lpstrFilter = "Page HTML\0*.html\0";
    o.lpstrFile = f; o.nMaxFile = PATHLEN; o.lpstrDefExt = "html";
    o.Flags = OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameA(&o)) return;
    if (!export_html(curfile, f)) MessageBoxA(win, f, "Export impossible", MB_ICONWARNING);
    layout();                  /* l'export réutilise la table des liens */
}

static void pdf_dialog(void) {
    OPENFILENAMEA o;
    char f[PATHLEN], *dot;
    if (!*curfile) return;
    strcpy(f, curfile);
    dot = strrchr(f, '.');
    if (dot && !strchr(dot, '\\')) *dot = 0;
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o; o.hwndOwner = win;
    o.lpstrFilter = "PDF\0*.pdf\0";
    o.lpstrFile = f; o.nMaxFile = PATHLEN; o.lpstrDefExt = "pdf";
    o.Flags = OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameA(&o)) return;
    if (!is_pdf(f) || !export_pdf(f)) MessageBoxA(win, f, "Export impossible", MB_ICONWARNING);
    layout();
}

static void menu(int y) {
    POINT p;
    int c, i;
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, 1, "Ouvrir...\tO");
    AppendMenuA(m, MF_STRING | (nhist ? 0 : MF_GRAYED), 2, "Page pr\xE9" "c\xE9" "dente");
    AppendMenuA(m, MF_STRING | (*curfile ? 0 : MF_GRAYED), 3, "Exporter en HTML...");
    AppendMenuA(m, MF_STRING | (*curfile ? 0 : MF_GRAYED), 5, "Exporter en PDF...");
    AppendMenuA(m, MF_STRING, 4, "Police...");
    AppendMenuA(m, MF_STRING | (webimg ? MF_CHECKED : 0), 7, "Charger les images web (curl)");
    for (i = 0; i < ncodes; i++)
        if (y >= codes[i].y0 - 26 && y < codes[i].y1) { AppendMenuA(m, MF_STRING, 6, "Copier le code"); break; }
    GetCursorPos(&p);
    c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, win, NULL);
    DestroyMenu(m);
    if (c == 1) open_dialog(); else if (c == 2) back();
    else if (c == 3) export_dialog(); else if (c == 4) choose_font();
    else if (c == 5) pdf_dialog(); else if (c == 6) copy_code(y);
    else if (c == 7) {
        webimg = !webimg;
        WriteProfileStringA("markdownXP", "web", webimg ? "1" : "0");
        layout();
    }
}

static int hit(LPARAM l) {
    int x = (short)LOWORD(l), y = (short)HIWORD(l) + scrolly, i;
    for (i = 0; i < nitems; i++)
        if (items[i].link != -1 && x >= items[i].x && x < items[i].x + items[i].w
            && y >= items[i].y && y < items[i].y + (items[i].s ? lh(items[i].size) : items[i].n)) return items[i].link;
    return -1;
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    PAINTSTRUCT ps;
    RECT r;
    int i;
    win = h;
    switch (m) {
    case WM_SIZE:
        GetClientRect(h, &r);
        if (r.right && r.right != width) layout(); else setscroll(scrolly);
        return 0;
    case WM_PAINT:
        BeginPaint(h, &ps);
        GetClientRect(h, &r);
        SetBkMode(ps.hdc, TRANSPARENT);
        for (i = 0; i < nitems; i++) {
            Item *it = &items[i];
            int y = it->y - scrolly;
            WCHAR w[WMAX];
            if (y + (it->s ? lh(it->size) : it->n) < 0 || y > r.bottom) continue;
            if (!it->s && it->size == 2) { draw_image(ps.hdc, it->style, it->x, y, it->w, it->n); continue; }
            if (!it->s) {
                RECT q;
                SetRect(&q, it->x, y, it->x + it->w, y + it->n);
                SetBkColor(ps.hdc, it->size ? RGB(246, 248, 250) : RGB(208, 215, 222));
                ExtTextOutW(ps.hdc, 0, 0, ETO_OPAQUE, &q, L"", 0, NULL);
                continue;
            }
            SelectObject(ps.hdc, font(it->style, it->size));
            SetTextColor(ps.hdc, it->link >= 0 ? RGB(9, 105, 218) : it->style & 16 ? RGB(89, 99, 110) : RGB(31, 35, 40));
            TextOutW(ps.hdc, it->x, y + px(it->size) / 6, w, wide(it->s, it->n, w));
        }
        EndPaint(h, &ps);
        return 0;
    case WM_VSCROLL:
        GetClientRect(h, &r);
        switch (LOWORD(wp)) {
        case SB_LINEUP: setscroll(scrolly - 20); break;
        case SB_LINEDOWN: setscroll(scrolly + 20); break;
        case SB_PAGEUP: setscroll(scrolly - r.bottom); break;
        case SB_PAGEDOWN: setscroll(scrolly + r.bottom); break;
        case SB_THUMBTRACK: {
            SCROLLINFO si;
            si.cbSize = sizeof si; si.fMask = SIF_TRACKPOS;
            GetScrollInfo(h, SB_VERT, &si); setscroll(si.nTrackPos);
        }
        }
        return 0;
    case WM_RBUTTONUP: menu((short)HIWORD(lp) + scrolly); return 0;
    case 0x020A: /* WM_MOUSEWHEEL */
        setscroll(scrolly - (short)HIWORD(wp) / 2); return 0;
    case WM_KEYDOWN:
        if (wp == VK_BACK) back();
        else if (wp == 'O') open_dialog();
        else if (wp == VK_UP) setscroll(scrolly - 20);
        else if (wp == VK_DOWN) setscroll(scrolly + 20);
        else if (wp == VK_PRIOR) setscroll(scrolly - 400);
        else if (wp == VK_NEXT) setscroll(scrolly + 400);
        else if (wp == VK_HOME) setscroll(0);
        else if (wp == VK_END) setscroll(total);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p); ScreenToClient(h, &p);
            SetCursor(LoadCursor(NULL, hit(MAKELPARAM(p.x, p.y)) != -1 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONUP:
        i = hit(lp);
        if (i == -2) copy_code((short)HIWORD(lp) + scrolly);
        if (i >= 0) {
            char u[PATHLEN];
            link_copy(i, u); follow(u);
        }
        return 0;
    case WM_DROPFILES: {
        char f[PATHLEN];
        if (DragQueryFileA((HDROP)wp, 0, f, PATHLEN)) open_file(f);
        DragFinish((HDROP)wp);
        return 0;
    }
    case WM_DESTROY: clean_temp(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show) {
    WNDCLASSA wc;
    MSG msg;
    (void)prev;
    webimg = GetProfileIntA("markdownXP", "web", 0) != 0;
    if (__argc > 3 && is_export(__argv[1]) && is_pdf(__argv[3])) {
        char *name;
        if (!GetFullPathNameA(__argv[2], PATHLEN, curfile, &name)) return 1;
        {
            int ok = export_pdf(__argv[3]);
            clean_temp();
            return ok ? 0 : 1;
        }
    }
    if (__argc > 2 && is_export(__argv[1]))
        return export_html(__argv[2], __argc > 3 ? __argv[3] : NULL) ? 0 : 1;
    GetProfileStringA("markdownXP", "police", LOBYTE(GetVersion()) >= 6 ? "Segoe UI" : "Arial", face, LF_FACESIZE);
    basepx = GetProfileIntA("markdownXP", "taille", 16);
    if (basepx < 8 || basepx > 48) basepx = 16;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc; wc.hInstance = hi; wc.lpszClassName = "markdownXP";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    RegisterClassA(&wc);
    win = CreateWindowA("markdownXP", "markdownXP - O : ouvrir, Retour arriere : page precedente, clic droit : menu",
        WS_OVERLAPPEDWINDOW | WS_VSCROLL, CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, NULL, NULL, hi, NULL);
    DragAcceptFiles(win, TRUE);
    ShowWindow(win, show);
    if (*cmd == '"') { cmd++; if (strchr(cmd, '"')) *strchr(cmd, '"') = 0; }
    if (*cmd) load(cmd, ""); else open_dialog();
    while (GetMessageA(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return 0;
}

#else
/* =================== interface terminal =================== */
static int col, indent, last = -1;
static char wanted[256];
static FILE *out;
static int colx[COLS + 1], limit = 76, dups, ncol, nrow;

static void newline(void) { fprintf(out, "\n%*s", indent, ""); col = indent; }
static void ui_block(int type, int level) {
    int depth = level < 0 ? -level - 1 : level;
    last = -1;
    fputs(type == CODE || type == ITEM ? "\n" : "\n\n", out);
    indent = type == ITEM ? 2 + depth * 2 : type == CODE || type == QUOTE ? 4 : 0;
    fprintf(out, "%*s", indent, ""); col = indent;
    if (type == HEAD) fprintf(out, "%.*s ", level, "######");
    if (type == ITEM && level >= 0) { fputs("* ", out); indent += 2; col = indent; }
    if (type == QUOTE) fputs("| ", out);
    if (type == RULE) fputs("----------------------------------------", out);
}
static void ui_word(const char *s, int n, int style, int link, int space) {
    (void)style;
    if (space && col > indent) {
        if (col + n > limit) newline(); else { fputc(' ', out); col++; }
    }
    if (link >= 0 && link != last) { fprintf(out, "[%d]", link + 1); col += 4; }
    fwrite(s, 1, n, out);
    while (n--) if ((*s++ & 0xC0) != 0x80) col++;
    last = link;
}
static void ui_anchor(const char *title) {
    if (*wanted && anchor_match(title, wanted, &dups)) fputs(">>> ", out);
}
static int ui_image(const char *url, int n, int link) { (void)url; (void)n; (void)link; return 0; }
static void border(void) {
    int i, j;
    fputc('+', out);
    for (i = 0; i < ncol; i++) {
        for (j = colx[i] + 1; j < colx[i + 1]; j++) fputc('-', out);
        fputc('+', out);
    }
    fputc('\n', out); col = 0;
}
static void ui_table(const int *chars, int ncols) {
    int i;
    colx[0] = 0; ncol = ncols; nrow = 0;
    for (i = 0; i < ncols; i++) colx[i + 1] = colx[i] + chars[i] + 3;
    fputs("\n\n", out); indent = 0; limit = 30000; last = -1;
    border();
}
static void pad(int to) {
    fprintf(out, "%*s|", to > col ? to - col : 1, "");
    col = (to > col ? to : col + 1) + 1;
}
static void ui_cell(int c) {
    if (c) pad(colx[c]); else { fputc('|', out); col = 1; }
    fputc(' ', out); col++;
}
static void ui_row(void) {
    pad(colx[ncol]);
    fputc('\n', out); col = 0;
    if (!nrow++) border();
}
static void ui_table_end(void) { border(); limit = 76; }

int main(int argc, char **argv) {
    char path[PATHLEN], cmd[64], anchor[256], url[PATHLEN], *src;
    int i, line, c, start;
    FILE *in;
    if (argc > 3 && is_export(argv[1]) && strstr(argv[3], ".pdf")) {
        fprintf(stderr, "PDF : version Windows uniquement\n");
        return 1;
    }
    if (argc > 2 && is_export(argv[1])) {
        if (strlen(argv[2]) < PATHLEN && export_html(argv[2], argc > 3 ? argv[3] : NULL)) return 0;
        fprintf(stderr, "export impossible : %s\n", argv[2]);
        return 1;
    }
    if (argc != 2 || strlen(argv[1]) >= PATHLEN) { fprintf(stderr, "usage: %s fichier.md\n", argv[0]); return 1; }
    strcpy(curfile, argv[1]);
    for (;;) {
        src = readfile(curfile);
        out = tmpfile();
        if (!src || !out) { perror(curfile); return 1; }
        freedoc();
        dups = 0;
        parse(strncmp(src, "\xEF\xBB\xBF", 3) ? src : src + 3);
        free(src);             /* rien ne reste en mémoire pendant la lecture */
        fputc('\n', out);
        rewind(out);
        in = out;
        /* pagination ; avec une ancre, on commence au titre marqué >>> */
        start = !*wanted;
        line = 0;
        {
            char buf[512];
            while (fgets(buf, sizeof buf, in)) {
                if (strstr(buf, ">>> ")) start = 1;
                if (!start) continue;
                fputs(buf, stdout);
                if (++line == 22) {
                    printf("-- Entree : suite, q : menu -- "); fflush(stdout);
                    c = getchar();
                    i = c;
                    while (c != '\n' && c != EOF) c = getchar();
                    if (i == 'q' || i == EOF) break;
                    line = 0;
                }
            }
        }
        fclose(in);
        *wanted = 0;
        for (;;) {
            printf("\n[numero] suivre, b retour, r relire, q quitter > "); fflush(stdout);
            if (!fgets(cmd, sizeof cmd, stdin) || *cmd == 'q') return 0;
            if (*cmd == 'r') break;
            if (*cmd == 'b' && nhist) { strcpy(curfile, history[nhist - 1]); pop_history(); break; }
            i = atoi(cmd) - 1;
            if (i < 0 || i >= nlinks) continue;
            /* le tampon est libéré : on relit le fichier pour retrouver l'adresse */
            src = readfile(curfile);
            out = tmpfile();
            if (!src || !out) continue;
            nlinks = 0; parse(src);
            fclose(out);
            if (i >= nlinks) { free(src); continue; }
            link_copy(i, url); free(src);
            if (is_web(url)) { printf("Lien web : %s\n", url); continue; }
            if (!resolve(url, path, anchor)) { printf("Lien non pris en charge : %s\n", url); continue; }
            in = fopen(path, "rb");
            if (!in) { perror(path); continue; }
            fclose(in);
            push_history(curfile);
            strcpy(curfile, path);
            strcpy(wanted, anchor);
            break;
        }
    }
}
#endif
