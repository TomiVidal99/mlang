#define _XOPEN_SOURCE 700

#include "workspace.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct {
    WorkspaceAddpath *items;
    size_t count;
    size_t capacity;
} AddpathList;

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} StrList;

typedef struct {
    const char *uri;
    const char *path;
    const char *dir;
    const char *text;
    const AnalysisResult *analysis;
    const WorkspaceAddpath *addpaths;
    size_t addpath_count;
} FileView;

typedef struct {
    FileView *items;
    size_t count;
    size_t capacity;
} FileViewList;

static char *str_dup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len + 1);
    return copy;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool lexical_normalize_path(const char *path, char *out, size_t out_cap) {
    if (!path || path[0] != '/' || out_cap < 2) return false;

    const char *segments[512];
    size_t seg_lens[512];
    size_t seg_count = 0;

    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (*p == '\0') break;
        const char *start = p;
        while (*p != '\0' && *p != '/') p++;
        size_t len = (size_t)(p - start);
        if (len == 1 && start[0] == '.') {
            continue;
        } else if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (seg_count > 0) seg_count--;
        } else if (seg_count < 512) {
            segments[seg_count] = start;
            seg_lens[seg_count] = len;
            seg_count++;
        }
    }

    if (seg_count == 0) {
        out[0] = '/';
        out[1] = '\0';
        return true;
    }

    size_t off = 0;
    for (size_t i = 0; i < seg_count; i++) {
        if (off + 1 + seg_lens[i] >= out_cap) return false;
        out[off++] = '/';
        memcpy(out + off, segments[i], seg_lens[i]);
        off += seg_lens[i];
    }
    out[off] = '\0';
    return true;
}

static bool normalize_path(const char *path, char *out, size_t out_cap) {
    if (!path || path[0] == '\0' || out_cap == 0) return false;
    char resolved[PATH_MAX];
    if (realpath(path, resolved) != NULL) {
        size_t len = strlen(resolved);
        if (len >= out_cap) return false;
        memcpy(out, resolved, len + 1);
        return true;
    }
    return lexical_normalize_path(path, out, out_cap);
}

static bool path_dirname(const char *path, char *out, size_t out_cap) {
    if (!path || path[0] == '\0' || out_cap < 2) return false;
    const char *slash = strrchr(path, '/');
    if (!slash) return false;
    if (slash == path) {
        out[0] = '/';
        out[1] = '\0';
        return true;
    }
    size_t len = (size_t)(slash - path);
    if (len >= out_cap) return false;
    memcpy(out, path, len);
    out[len] = '\0';
    return true;
}

static void path_stem(const char *path_or_uri, char *out, size_t out_cap) {
    out[0] = '\0';
    if (!path_or_uri || out_cap == 0) return;
    const char *slash = strrchr(path_or_uri, '/');
    const char *base = slash ? slash + 1 : path_or_uri;
    size_t len = strlen(base);
    if (len >= 2 && base[len - 2] == '.' && base[len - 1] == 'm') {
        len -= 2;
    }
    if (len >= out_cap) len = out_cap - 1;
    memcpy(out, base, len);
    out[len] = '\0';
}

static bool is_directory(const char *path) {
    if (!path) return false;
    struct stat st;
    if (stat(path, &st) != 0) return false;
    return S_ISDIR(st.st_mode);
}

static bool is_regular_file(const char *path) {
    if (!path) return false;
    struct stat st;
    if (stat(path, &st) != 0) return false;
    return S_ISREG(st.st_mode);
}

static bool ends_with_m(const char *name) {
    if (!name) return false;
    size_t len = strlen(name);
    return len >= 3 && name[len - 2] == '.' && name[len - 1] == 'm';
}

bool workspace_uri_to_path(const char *uri, char *out, size_t out_cap) {
    if (!uri || !out || out_cap == 0) return false;

    const char *rest = NULL;
    if (strncmp(uri, "file://localhost/", 17) == 0) {
        rest = uri + 16;
    } else if (strncmp(uri, "file:///", 8) == 0) {
        rest = uri + 7;
    } else {
        return false;
    }

    char decoded[PATH_MAX];
    size_t di = 0;
    for (size_t i = 0; rest[i] != '\0' && di + 1 < sizeof(decoded); i++) {
        if (rest[i] == '%' && rest[i + 1] != '\0' && rest[i + 2] != '\0') {
            int hi = hex_val(rest[i + 1]);
            int lo = hex_val(rest[i + 2]);
            if (hi >= 0 && lo >= 0) {
                decoded[di++] = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        decoded[di++] = rest[i];
    }
    decoded[di] = '\0';

    return normalize_path(decoded, out, out_cap);
}

bool workspace_path_to_uri(const char *path, char *out, size_t out_cap) {
    if (!path || path[0] != '/' || !out || out_cap < 8) return false;

    static const char HEX[] = "0123456789ABCDEF";
    const char *prefix = "file://";
    size_t off = strlen(prefix);
    if (off >= out_cap) return false;
    memcpy(out, prefix, off);

    for (size_t i = 0; path[i] != '\0'; i++) {
        unsigned char c = (unsigned char)path[i];
        bool safe = isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~';
        if (safe) {
            if (off + 1 >= out_cap) return false;
            out[off++] = (char)c;
        } else {
            if (off + 3 >= out_cap) return false;
            out[off++] = '%';
            out[off++] = HEX[(c >> 4) & 0xF];
            out[off++] = HEX[c & 0xF];
        }
    }
    out[off] = '\0';
    return true;
}

static void free_addpaths(WorkspaceAddpath *addpaths, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(addpaths[i].path);
    }
    free(addpaths);
}

static void free_open_doc_contents(WorkspaceOpenDoc *doc) {
    free(doc->uri);
    free(doc->path);
    free(doc->dir);
    free(doc->text);
    if (doc->has_analysis) {
        visitor_free(&doc->analysis);
    }
    free_addpaths(doc->addpaths, doc->addpath_count);
    memset(doc, 0, sizeof(*doc));
}

static void free_cached_file_contents(WorkspaceCachedFile *cf) {
    free(cf->uri);
    free(cf->path);
    free(cf->dir);
    free(cf->text);
    visitor_free(&cf->analysis);
    free_addpaths(cf->addpaths, cf->addpath_count);
    memset(cf, 0, sizeof(*cf));
}

static void add_addpath_entry(AddpathList *list, const char *norm_dir, bool recursive) {
    if (!norm_dir || norm_dir[0] == '\0') return;
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].path, norm_dir) == 0) {
            if (recursive) list->items[i].recursive = true;
            return;
        }
    }
    if (list->count >= list->capacity) {
        size_t new_cap = list->capacity == 0 ? 4 : list->capacity * 2;
        WorkspaceAddpath *new_items = realloc(list->items, new_cap * sizeof(WorkspaceAddpath));
        if (!new_items) return;
        list->items = new_items;
        list->capacity = new_cap;
    }
    list->items[list->count].path = str_dup(norm_dir);
    list->items[list->count].recursive = recursive;
    list->count++;
}

static bool unquote_matlab_string(const char *raw, char *out, size_t out_cap) {
    if (!raw || out_cap == 0) return false;
    size_t len = strlen(raw);
    if (len < 2) return false;
    char quote = raw[0];
    if ((quote != '\'' && quote != '"') || raw[len - 1] != quote) return false;

    size_t oi = 0;
    for (size_t i = 1; i + 1 < len && oi + 1 < out_cap; i++) {
        if (raw[i] == quote && i + 2 < len && raw[i + 1] == quote) {
            out[oi++] = quote;
            i++;
        } else {
            out[oi++] = raw[i];
        }
    }
    out[oi] = '\0';
    return true;
}

static bool join_path(const char *base, const char *rel, char *out, size_t out_cap) {
    if (!base || !rel || out_cap == 0) return false;
    size_t blen = strlen(base);
    size_t rlen = strlen(rel);
    bool need_slash = (blen > 0 && base[blen - 1] != '/');
    if (blen + (need_slash ? 1 : 0) + rlen >= out_cap) return false;
    memcpy(out, base, blen);
    size_t off = blen;
    if (need_slash) out[off++] = '/';
    memcpy(out + off, rel, rlen + 1);
    return true;
}

static bool resolve_dir_candidate(const Workspace *ws, const char *file_dir, const char *raw_dir,
                                  char *out_norm, size_t out_cap) {
    if (!raw_dir || raw_dir[0] == '\0') return false;

    if (raw_dir[0] == '/') {
        if (!is_directory(raw_dir)) return false;
        return normalize_path(raw_dir, out_norm, out_cap);
    }

    char combined[PATH_MAX];
    if (file_dir && file_dir[0] != '\0' &&
        join_path(file_dir, raw_dir, combined, sizeof(combined)) &&
        is_directory(combined)) {
        return normalize_path(combined, out_norm, out_cap);
    }

    if (ws && ws->root_dir && (!file_dir || strcmp(ws->root_dir, file_dir) != 0) &&
        join_path(ws->root_dir, raw_dir, combined, sizeof(combined)) &&
        is_directory(combined)) {
        return normalize_path(combined, out_norm, out_cap);
    }

    return false;
}

static bool eval_path_expr(const ASTNode *expr, char *out, size_t out_cap, bool *is_recursive) {
    if (!expr || out_cap == 0) return false;

    if (expr->type == AST_STRING) {
        return unquote_matlab_string(expr->data.literal.raw, out, out_cap);
    }

    if (expr->type == AST_IDENTIFIER) {
        if (strcmp(expr->data.ident.name, "pwd") == 0) {
            snprintf(out, out_cap, ".");
            return true;
        }
        return false;
    }

    if (expr->type == AST_CALL && expr->data.call.callee &&
        expr->data.call.callee->type == AST_IDENTIFIER) {
        const char *fn_name = expr->data.call.callee->data.ident.name;

        if (strcmp(fn_name, "genpath") == 0) {
            if (expr->data.call.args.count == 0) return false;
            if (is_recursive) *is_recursive = true;
            return eval_path_expr(expr->data.call.args.items[0], out, out_cap, is_recursive);
        }

        if (strcmp(fn_name, "fileparts") == 0) {
            snprintf(out, out_cap, ".");
            return true;
        }

        if (strcmp(fn_name, "fullfile") == 0) {
            out[0] = '\0';
            size_t off = 0;
            for (size_t i = 0; i < expr->data.call.args.count; i++) {
                char part[PATH_MAX];
                if (!eval_path_expr(expr->data.call.args.items[i], part, sizeof(part), NULL)) {
                    return false;
                }
                if (part[0] == '\0') continue;
                if (off > 0 && out[off - 1] != '/' && part[0] != '/') {
                    if (off + 1 >= out_cap) return false;
                    out[off++] = '/';
                }
                size_t plen = strlen(part);
                if (off + plen >= out_cap) return false;
                memcpy(out + off, part, plen);
                off += plen;
                out[off] = '\0';
            }
            return off > 0;
        }
    }

    return false;
}

static void record_addpath_value(const Workspace *ws, const char *file_dir, const char *raw_val,
                                 bool recursive, AddpathList *out) {
    if (!raw_val || raw_val[0] == '\0') return;

    char norm_dir[PATH_MAX];
    if (resolve_dir_candidate(ws, file_dir, raw_val, norm_dir, sizeof(norm_dir))) {
        add_addpath_entry(out, norm_dir, recursive);
        return;
    }

    if (raw_val[0] == '-') {
        return;
    }

    if (strchr(raw_val, ':') != NULL) {
        char *copy = str_dup(raw_val);
        if (!copy) return;
        char *cur = copy;
        while (cur) {
            char *colon = strchr(cur, ':');
            if (colon) *colon = '\0';
            if (cur[0] != '\0' && resolve_dir_candidate(ws, file_dir, cur, norm_dir, sizeof(norm_dir))) {
                add_addpath_entry(out, norm_dir, recursive);
            }
            cur = colon ? colon + 1 : NULL;
        }
        free(copy);
    }
}

static void walk_ast_for_addpaths(const Workspace *ws, const ASTNode *node,
                                  const char *file_dir, AddpathList *out) {
    if (!node) return;

    switch (node->type) {
        case AST_PROGRAM:
            for (size_t i = 0; i < node->data.program.body.count; i++) {
                walk_ast_for_addpaths(ws, node->data.program.body.items[i], file_dir, out);
            }
            break;
        case AST_FUNCTION:
            walk_ast_for_addpaths(ws, node->data.func.body, file_dir, out);
            break;
        case AST_BLOCK:
            for (size_t i = 0; i < node->data.block.stmts.count; i++) {
                walk_ast_for_addpaths(ws, node->data.block.stmts.items[i], file_dir, out);
            }
            break;
        case AST_ASSIGN:
            walk_ast_for_addpaths(ws, node->data.assign.value, file_dir, out);
            break;
        case AST_EXPR_STMT:
            walk_ast_for_addpaths(ws, node->data.expr_stmt.expr, file_dir, out);
            break;
        case AST_IF:
            walk_ast_for_addpaths(ws, node->data.if_stmt.cond, file_dir, out);
            walk_ast_for_addpaths(ws, node->data.if_stmt.then_branch, file_dir, out);
            walk_ast_for_addpaths(ws, node->data.if_stmt.else_branch, file_dir, out);
            break;
        case AST_FOR:
            walk_ast_for_addpaths(ws, node->data.for_stmt.body, file_dir, out);
            break;
        case AST_WHILE:
            walk_ast_for_addpaths(ws, node->data.while_stmt.body, file_dir, out);
            break;
        case AST_CALL:
            if (node->data.call.callee && node->data.call.callee->type == AST_IDENTIFIER &&
                strcmp(node->data.call.callee->data.ident.name, "addpath") == 0) {
                for (size_t i = 0; i < node->data.call.args.count; i++) {
                    char path_buf[PATH_MAX];
                    bool recursive = false;
                    if (eval_path_expr(node->data.call.args.items[i], path_buf, sizeof(path_buf), &recursive)) {
                        record_addpath_value(ws, file_dir, path_buf, recursive, out);
                    }
                }
            }
            for (size_t i = 0; i < node->data.call.args.count; i++) {
                walk_ast_for_addpaths(ws, node->data.call.args.items[i], file_dir, out);
            }
            break;
        default:
            break;
    }
}

static void extract_addpaths(const Workspace *ws, const ASTNode *ast, const char *file_dir,
                             WorkspaceAddpath **out_items, size_t *out_count) {
    AddpathList list = {0};
    walk_ast_for_addpaths(ws, ast, file_dir, &list);
    *out_items = list.items;
    *out_count = list.count;
}

void workspace_init(Workspace *ws) {
    memset(ws, 0, sizeof(*ws));
    ws->dialect = MLANG_DIALECT_OCTAVE;
}

void workspace_set_dialect(Workspace *ws, MlangDialect dialect) {
    if (!ws) return;
    ws->dialect = dialect;
}

void workspace_free(Workspace *ws) {
    if (!ws) return;
    free(ws->root_dir);
    for (size_t i = 0; i < ws->open_count; i++) {
        free_open_doc_contents(&ws->open_docs[i]);
    }
    free(ws->open_docs);
    for (size_t i = 0; i < ws->cache_count; i++) {
        free_cached_file_contents(&ws->cache[i]);
    }
    free(ws->cache);
    memset(ws, 0, sizeof(*ws));
}

void workspace_set_root_path(Workspace *ws, const char *root_path) {
    if (!ws || !root_path || root_path[0] == '\0') return;
    char norm[PATH_MAX];
    if (!normalize_path(root_path, norm, sizeof(norm))) return;
    free(ws->root_dir);
    ws->root_dir = str_dup(norm);
}

void workspace_set_root_uri(Workspace *ws, const char *root_uri) {
    if (!ws || !root_uri) return;
    char path[PATH_MAX];
    if (workspace_uri_to_path(root_uri, path, sizeof(path))) {
        workspace_set_root_path(ws, path);
    }
}

WorkspaceOpenDoc *workspace_find_doc(Workspace *ws, const char *uri) {
    if (!ws || !uri) return NULL;
    for (size_t i = 0; i < ws->open_count; i++) {
        if (strcmp(ws->open_docs[i].uri, uri) == 0) {
            return &ws->open_docs[i];
        }
    }
    return NULL;
}

static const WorkspaceOpenDoc *find_open_doc_by_path(const Workspace *ws, const char *norm_path) {
    if (!ws || !norm_path) return NULL;
    for (size_t i = 0; i < ws->open_count; i++) {
        if (ws->open_docs[i].path && strcmp(ws->open_docs[i].path, norm_path) == 0) {
            return &ws->open_docs[i];
        }
    }
    return NULL;
}

WorkspaceOpenDoc *workspace_upsert_doc(Workspace *ws, const char *uri, const char *text) {
    if (!ws || !uri || !text) return NULL;

    WorkspaceOpenDoc *doc = workspace_find_doc(ws, uri);
    if (!doc) {
        if (ws->open_count >= ws->open_capacity) {
            size_t new_cap = ws->open_capacity == 0 ? 8 : ws->open_capacity * 2;
            WorkspaceOpenDoc *new_docs = realloc(ws->open_docs, new_cap * sizeof(WorkspaceOpenDoc));
            if (!new_docs) return NULL;
            ws->open_docs = new_docs;
            ws->open_capacity = new_cap;
        }
        doc = &ws->open_docs[ws->open_count++];
        memset(doc, 0, sizeof(*doc));
        doc->uri = str_dup(uri);

        char path_buf[PATH_MAX];
        if (workspace_uri_to_path(uri, path_buf, sizeof(path_buf))) {
            doc->path = str_dup(path_buf);
            char dir_buf[PATH_MAX];
            if (path_dirname(path_buf, dir_buf, sizeof(dir_buf))) {
                doc->dir = str_dup(dir_buf);
            }
        }
    }

    free(doc->text);
    doc->text = str_dup(text);

    if (doc->has_analysis) {
        visitor_free(&doc->analysis);
        doc->has_analysis = false;
    }
    free_addpaths(doc->addpaths, doc->addpath_count);
    doc->addpaths = NULL;
    doc->addpath_count = 0;

    Parser p;
    parser_init(&p, doc->text);
    ASTNode *ast = parser_parse(&p);
    visitor_analyze_with_dialect(&doc->analysis, &p, ast, ws->dialect);
    doc->has_analysis = true;
    extract_addpaths(ws, ast, doc->dir, &doc->addpaths, &doc->addpath_count);

    ast_free(ast);
    parser_free(&p);
    return doc;
}

void workspace_remove_doc(Workspace *ws, const char *uri) {
    if (!ws || !uri) return;
    for (size_t i = 0; i < ws->open_count; i++) {
        if (strcmp(ws->open_docs[i].uri, uri) == 0) {
            free_open_doc_contents(&ws->open_docs[i]);
            ws->open_docs[i] = ws->open_docs[ws->open_count - 1];
            ws->open_count--;
            return;
        }
    }
}

static char *read_file_text(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);

    char *buf = malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t read_bytes = fread(buf, 1, (size_t)sz, f);
    buf[read_bytes] = '\0';
    fclose(f);
    if (out_len) *out_len = read_bytes;
    return buf;
}

static const WorkspaceCachedFile *get_or_load_cached_file(Workspace *ws, const char *norm_path) {
    struct stat st;
    if (stat(norm_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return NULL;
    }

    WorkspaceCachedFile *cf = NULL;
    for (size_t i = 0; i < ws->cache_count; i++) {
        if (strcmp(ws->cache[i].path, norm_path) == 0) {
            cf = &ws->cache[i];
            break;
        }
    }

    if (cf &&
        cf->mtime_sec == st.st_mtim.tv_sec &&
        cf->mtime_nsec == st.st_mtim.tv_nsec &&
        cf->size == st.st_size) {
        return cf;
    }

    char *text = read_file_text(norm_path, NULL);
    if (!text) return NULL;

    if (!cf) {
        if (ws->cache_count >= ws->cache_capacity) {
            size_t new_cap = ws->cache_capacity == 0 ? 16 : ws->cache_capacity * 2;
            WorkspaceCachedFile *new_cache = realloc(ws->cache, new_cap * sizeof(WorkspaceCachedFile));
            if (!new_cache) {
                free(text);
                return NULL;
            }
            ws->cache = new_cache;
            ws->cache_capacity = new_cap;
        }
        cf = &ws->cache[ws->cache_count++];
        memset(cf, 0, sizeof(*cf));
        cf->path = str_dup(norm_path);
        char uri_buf[PATH_MAX * 3];
        if (workspace_path_to_uri(norm_path, uri_buf, sizeof(uri_buf))) {
            cf->uri = str_dup(uri_buf);
        } else {
            cf->uri = str_dup(norm_path);
        }
        char dir_buf[PATH_MAX];
        if (path_dirname(norm_path, dir_buf, sizeof(dir_buf))) {
            cf->dir = str_dup(dir_buf);
        }
    } else {
        free(cf->text);
        visitor_free(&cf->analysis);
        free_addpaths(cf->addpaths, cf->addpath_count);
        cf->text = NULL;
        cf->addpaths = NULL;
        cf->addpath_count = 0;
    }

    cf->text = text;
    cf->mtime_sec = st.st_mtim.tv_sec;
    cf->mtime_nsec = st.st_mtim.tv_nsec;
    cf->size = st.st_size;

    Parser p;
    parser_init(&p, cf->text);
    ASTNode *ast = parser_parse(&p);
    visitor_analyze_with_dialect(&cf->analysis, &p, ast, ws->dialect);
    extract_addpaths(ws, ast, cf->dir, &cf->addpaths, &cf->addpath_count);

    ast_free(ast);
    parser_free(&p);
    return cf;
}

static void str_list_push_unique(StrList *list, const char *s) {
    if (!s || s[0] == '\0') return;
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i], s) == 0) return;
    }
    if (list->count >= list->capacity) {
        size_t new_cap = list->capacity == 0 ? 8 : list->capacity * 2;
        char **new_items = realloc(list->items, new_cap * sizeof(char *));
        if (!new_items) return;
        list->items = new_items;
        list->capacity = new_cap;
    }
    list->items[list->count++] = str_dup(s);
}

static void str_list_free(StrList *list) {
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i]);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static int cmp_str_ptr(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static void enqueue_dir(StrList *dir_queue, const char *dir_path, bool recursive) {
    if (!dir_path || dir_path[0] == '\0') return;
    char norm[PATH_MAX];
    if (!normalize_path(dir_path, norm, sizeof(norm))) return;

    str_list_push_unique(dir_queue, norm);
    if (!recursive || !is_directory(norm)) return;

    DIR *d = opendir(norm);
    if (!d) return;

    StrList subdirs = {0};
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char child[PATH_MAX];
        if (join_path(norm, ent->d_name, child, sizeof(child)) && is_directory(child)) {
            str_list_push_unique(&subdirs, child);
        }
    }
    closedir(d);

    if (subdirs.count > 1) {
        qsort(subdirs.items, subdirs.count, sizeof(char *), cmp_str_ptr);
    }
    for (size_t i = 0; i < subdirs.count; i++) {
        enqueue_dir(dir_queue, subdirs.items[i], true);
    }
    str_list_free(&subdirs);
}

static bool addpath_matches_dir(const WorkspaceAddpath *ap, const char *target_dir) {
    if (!ap || !ap->path || !target_dir) return false;
    if (strcmp(ap->path, target_dir) == 0) return true;
    if (!ap->recursive) return false;
    size_t ap_len = strlen(ap->path);
    return strncmp(target_dir, ap->path, ap_len) == 0 && target_dir[ap_len] == '/';
}

static void file_view_list_add(FileViewList *list, const FileView *fv) {
    for (size_t i = 0; i < list->count; i++) {
        if (fv->path && list->items[i].path && strcmp(list->items[i].path, fv->path) == 0) {
            return;
        }
        if (strcmp(list->items[i].uri, fv->uri) == 0) {
            return;
        }
    }
    if (list->count >= list->capacity) {
        size_t new_cap = list->capacity == 0 ? 16 : list->capacity * 2;
        FileView *new_items = realloc(list->items, new_cap * sizeof(FileView));
        if (!new_items) return;
        list->items = new_items;
        list->capacity = new_cap;
    }
    list->items[list->count++] = *fv;
}

static FileView view_from_open_doc(const WorkspaceOpenDoc *doc) {
    FileView fv = {
        .uri = doc->uri,
        .path = doc->path,
        .dir = doc->dir,
        .text = doc->text,
        .analysis = doc->has_analysis ? &doc->analysis : NULL,
        .addpaths = doc->addpaths,
        .addpath_count = doc->addpath_count,
    };
    return fv;
}

static FileView view_from_cached(const WorkspaceCachedFile *cf) {
    FileView fv = {
        .uri = cf->uri,
        .path = cf->path,
        .dir = cf->dir,
        .text = cf->text,
        .analysis = &cf->analysis,
        .addpaths = cf->addpaths,
        .addpath_count = cf->addpath_count,
    };
    return fv;
}

static void enqueue_file_addpaths(StrList *dir_queue, const FileView *fv) {
    for (size_t i = 0; i < fv->addpath_count; i++) {
        enqueue_dir(dir_queue, fv->addpaths[i].path, fv->addpaths[i].recursive);
    }
}

static void collect_workspace_files(Workspace *ws, const WorkspaceOpenDoc *active_doc, FileViewList *out_files) {
    memset(out_files, 0, sizeof(*out_files));
    if (!ws || !active_doc) return;

    StrList dir_queue = {0};
    if (active_doc->dir) {
        enqueue_dir(&dir_queue, active_doc->dir, false);
    }
    if (ws->root_dir) {
        enqueue_dir(&dir_queue, ws->root_dir, false);
    }

    if (active_doc->dir) {
        for (size_t i = 0; i < ws->open_count; i++) {
            const WorkspaceOpenDoc *od = &ws->open_docs[i];
            if (!od->dir) continue;
            for (size_t j = 0; j < od->addpath_count; j++) {
                if (addpath_matches_dir(&od->addpaths[j], active_doc->dir)) {
                    enqueue_dir(&dir_queue, od->dir, false);
                    break;
                }
            }
        }
    }

    FileView active_fv = view_from_open_doc(active_doc);
    file_view_list_add(out_files, &active_fv);
    enqueue_file_addpaths(&dir_queue, &active_fv);

    for (size_t dir_idx = 0; dir_idx < dir_queue.count; dir_idx++) {
        const char *cur_dir = dir_queue.items[dir_idx];

        DIR *d = opendir(cur_dir);
        if (d) {
            StrList file_paths = {0};
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (!ends_with_m(ent->d_name)) continue;
                char full[PATH_MAX];
                if (join_path(cur_dir, ent->d_name, full, sizeof(full)) && is_regular_file(full)) {
                    char norm_file[PATH_MAX];
                    if (normalize_path(full, norm_file, sizeof(norm_file))) {
                        str_list_push_unique(&file_paths, norm_file);
                    }
                }
            }
            closedir(d);

            if (file_paths.count > 1) {
                qsort(file_paths.items, file_paths.count, sizeof(char *), cmp_str_ptr);
            }

            for (size_t fi = 0; fi < file_paths.count; fi++) {
                const char *fpath = file_paths.items[fi];
                const WorkspaceOpenDoc *od = find_open_doc_by_path(ws, fpath);
                if (od) {
                    FileView fv = view_from_open_doc(od);
                    file_view_list_add(out_files, &fv);
                    enqueue_file_addpaths(&dir_queue, &fv);
                } else {
                    const WorkspaceCachedFile *cf = get_or_load_cached_file(ws, fpath);
                    if (cf) {
                        FileView fv = view_from_cached(cf);
                        file_view_list_add(out_files, &fv);
                        enqueue_file_addpaths(&dir_queue, &fv);
                    }
                }
            }
            str_list_free(&file_paths);
        }

        for (size_t oi = 0; oi < ws->open_count; oi++) {
            const WorkspaceOpenDoc *od = &ws->open_docs[oi];
            if (od->dir && strcmp(od->dir, cur_dir) == 0) {
                FileView fv = view_from_open_doc(od);
                file_view_list_add(out_files, &fv);
                enqueue_file_addpaths(&dir_queue, &fv);
            }
        }
    }

    str_list_free(&dir_queue);
}

static const SymbolRef *find_ref_at(const AnalysisResult *res, size_t line, size_t column) {
    if (!res) return NULL;
    for (size_t i = 0; i < res->ref_count; i++) {
        const SymbolRef *ref = &res->refs[i];
        if (ref->line == line && column >= ref->column && column <= ref->column + ref->length) {
            return ref;
        }
    }
    return NULL;
}

static bool extract_ref_name(const char *text, const SymbolRef *ref, char *buf, size_t buf_cap) {
    if (!text || !ref || ref->length == 0 || buf_cap == 0) return false;

    size_t cur_line = 0;
    size_t idx = 0;
    while (text[idx] != '\0' && cur_line < ref->line) {
        if (text[idx] == '\n') cur_line++;
        idx++;
    }
    if (cur_line != ref->line) return false;

    size_t cur_col = 0;
    while (text[idx] != '\0' && text[idx] != '\n' && cur_col < ref->column) {
        idx++;
        cur_col++;
    }
    if (cur_col != ref->column) return false;

    size_t avail = 0;
    while (avail < ref->length && text[idx + avail] != '\0' && text[idx + avail] != '\n') {
        avail++;
    }
    if (avail != ref->length) return false;

    size_t copy_len = avail < buf_cap - 1 ? avail : buf_cap - 1;
    memcpy(buf, text + idx, copy_len);
    buf[copy_len] = '\0';
    return true;
}

static const Symbol *find_first_top_function(const AnalysisResult *res) {
    if (!res) return NULL;
    for (size_t i = 0; i < res->symbol_count; i++) {
        const Symbol *sym = &res->symbols[i];
        if (sym->kind == SYMBOL_FUNCTION && sym->scope_id == 0) {
            return sym;
        }
    }
    return NULL;
}

static bool find_workspace_function_def(const FileViewList *files, const char *active_dir,
                                        const char *name, const FileView **out_file,
                                        const Symbol **out_sym) {
    const FileView *best_file = NULL;
    const Symbol *best_sym = NULL;
    int best_score = -1;

    for (size_t fi = 0; fi < files->count; fi++) {
        const FileView *fv = &files->items[fi];
        if (!fv->analysis) continue;

        char stem[256];
        path_stem(fv->path ? fv->path : fv->uri, stem, sizeof(stem));
        const Symbol *first_fn = find_first_top_function(fv->analysis);
        bool in_active_dir = active_dir && fv->dir && strcmp(active_dir, fv->dir) == 0;

        for (size_t si = 0; si < fv->analysis->symbol_count; si++) {
            const Symbol *sym = &fv->analysis->symbols[si];
            if (sym->kind != SYMBOL_FUNCTION || sym->scope_id != 0) continue;
            if (strcmp(sym->name, name) != 0) continue;

            int score = 1;
            if (strcmp(sym->name, stem) == 0) {
                score = in_active_dir ? 6 : 5;
            } else if (sym == first_fn) {
                score = in_active_dir ? 4 : 3;
            } else if (in_active_dir) {
                score = 2;
            }

            if (score > best_score) {
                best_score = score;
                best_file = fv;
                best_sym = sym;
            }
        }
    }

    if (best_file && best_sym) {
        if (out_file) *out_file = best_file;
        if (out_sym) *out_sym = best_sym;
        return true;
    }
    return false;
}

static const FileView *find_script_file_by_name(const FileViewList *files, const char *active_dir, const char *name) {
    const FileView *best = NULL;
    int best_score = -1;

    for (size_t fi = 0; fi < files->count; fi++) {
        const FileView *fv = &files->items[fi];
        char stem[256];
        path_stem(fv->path ? fv->path : fv->uri, stem, sizeof(stem));
        if (strcmp(stem, name) != 0) continue;

        bool is_script = (find_first_top_function(fv->analysis) == NULL);
        bool in_active_dir = active_dir && fv->dir && strcmp(active_dir, fv->dir) == 0;
        int score = (is_script ? 2 : 0) + (in_active_dir ? 1 : 0);
        if (score > best_score) {
            best_score = score;
            best = fv;
        }
    }
    return best;
}

static void add_location(WorkspaceLocationList *list, const char *uri,
                         size_t line, size_t col, size_t end_line, size_t end_col, const char *detail) {
    if (list->count >= list->capacity) {
        size_t new_cap = list->capacity == 0 ? 8 : list->capacity * 2;
        WorkspaceLocation *new_items = realloc(list->items, new_cap * sizeof(WorkspaceLocation));
        if (!new_items) return;
        list->items = new_items;
        list->capacity = new_cap;
    }
    WorkspaceLocation *loc = &list->items[list->count++];
    memset(loc, 0, sizeof(*loc));
    loc->uri = str_dup(uri);
    loc->line = line;
    loc->column = col;
    loc->end_line = end_line;
    loc->end_column = end_col;
    loc->detail = detail ? str_dup(detail) : NULL;
}

static int cmp_location(const void *a, const void *b) {
    const WorkspaceLocation *la = (const WorkspaceLocation *)a;
    const WorkspaceLocation *lb = (const WorkspaceLocation *)b;
    int u = strcmp(la->uri, lb->uri);
    if (u != 0) return u;
    if (la->line != lb->line) return la->line < lb->line ? -1 : 1;
    if (la->column != lb->column) return la->column < lb->column ? -1 : 1;
    return 0;
}

static void sort_and_dedup_locations(WorkspaceLocationList *list) {
    if (list->count <= 1) return;
    qsort(list->items, list->count, sizeof(WorkspaceLocation), cmp_location);

    size_t write_idx = 1;
    for (size_t i = 1; i < list->count; i++) {
        const WorkspaceLocation *prev = &list->items[write_idx - 1];
        WorkspaceLocation *cur = &list->items[i];
        if (strcmp(prev->uri, cur->uri) == 0 &&
            prev->line == cur->line &&
            prev->column == cur->column) {
            workspace_free_location(cur);
        } else {
            list->items[write_idx++] = *cur;
        }
    }
    list->count = write_idx;
}

bool workspace_find_definition(Workspace *ws, const char *uri, size_t line, size_t column, WorkspaceLocation *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));

    WorkspaceOpenDoc *doc = workspace_find_doc(ws, uri);
    if (!doc || !doc->has_analysis) return false;

    const Symbol *local_def = visitor_find_definition(&doc->analysis, line, column);
    if (local_def) {
        out->uri = str_dup(doc->uri);
        out->line = local_def->line;
        out->column = local_def->column;
        out->end_line = local_def->line;
        out->end_column = local_def->column + strlen(local_def->name);
        out->detail = str_dup((local_def->detail && local_def->detail[0]) ? local_def->detail : local_def->name);
        out->doc = local_def->doc ? str_dup(local_def->doc) : NULL;
        return true;
    }

    const SymbolRef *ref = find_ref_at(&doc->analysis, line, column);
    if (!ref || ref->symbol_index >= 0) return false;

    char target_name[256];
    if (!extract_ref_name(doc->text, ref, target_name, sizeof(target_name))) return false;

    FileViewList files;
    collect_workspace_files(ws, doc, &files);

    const FileView *def_file = NULL;
    const Symbol *def_sym = NULL;
    bool found = find_workspace_function_def(&files, doc->dir, target_name, &def_file, &def_sym);
    if (found) {
        out->uri = str_dup(def_file->uri);
        out->line = def_sym->line;
        out->column = def_sym->column;
        out->end_line = def_sym->line;
        out->end_column = def_sym->column + strlen(def_sym->name);
        out->detail = str_dup((def_sym->detail && def_sym->detail[0]) ? def_sym->detail : def_sym->name);
        out->doc = def_sym->doc ? str_dup(def_sym->doc) : NULL;
        free(files.items);
        return true;
    }

    const FileView *script_file = find_script_file_by_name(&files, doc->dir, target_name);
    if (script_file) {
        char detail_buf[320];
        snprintf(detail_buf, sizeof(detail_buf), "script %s.m", target_name);
        out->uri = str_dup(script_file->uri);
        out->line = 0;
        out->column = 0;
        out->end_line = 0;
        out->end_column = 0;
        out->detail = str_dup(detail_buf);
        free(files.items);
        return true;
    }

    free(files.items);
    return false;
}

static void collect_local_references(const WorkspaceOpenDoc *doc, size_t line, size_t column,
                                     bool include_declaration, WorkspaceLocationList *out) {
    ReferenceList refs;
    visitor_find_references(&doc->analysis, line, column, include_declaration, &refs);
    for (size_t i = 0; i < refs.count; i++) {
        const SymbolRef *r = &refs.items[i];
        add_location(out, doc->uri, r->line, r->column, r->line, r->column + r->length, NULL);
    }
    visitor_free_references(&refs);
}

void workspace_find_references(Workspace *ws, const char *uri, size_t line, size_t column,
                               bool include_declaration, WorkspaceLocationList *out) {
    memset(out, 0, sizeof(*out));
    WorkspaceOpenDoc *doc = workspace_find_doc(ws, uri);
    if (!doc || !doc->has_analysis) return;

    const SymbolRef *cursor_ref = find_ref_at(&doc->analysis, line, column);
    if (!cursor_ref) return;

    char target_name[256];
    const Symbol *local_sym = NULL;
    if (cursor_ref->symbol_index >= 0 &&
        (size_t)cursor_ref->symbol_index < doc->analysis.symbol_count) {
        local_sym = &doc->analysis.symbols[cursor_ref->symbol_index];
        if (local_sym->kind != SYMBOL_FUNCTION || local_sym->scope_id != 0) {
            collect_local_references(doc, line, column, include_declaration, out);
            return;
        }
        snprintf(target_name, sizeof(target_name), "%s", local_sym->name);
    } else {
        if (!extract_ref_name(doc->text, cursor_ref, target_name, sizeof(target_name))) {
            return;
        }
    }

    FileViewList files;
    collect_workspace_files(ws, doc, &files);

    const FileView *def_file = NULL;
    const Symbol *def_sym = NULL;
    bool has_fn_def = find_workspace_function_def(&files, doc->dir, target_name, &def_file, &def_sym);
    const FileView *script_file = has_fn_def ? NULL : find_script_file_by_name(&files, doc->dir, target_name);

    if (local_sym) {
        if (!has_fn_def || !def_file || strcmp(def_file->uri, doc->uri) != 0) {
            free(files.items);
            collect_local_references(doc, line, column, include_declaration, out);
            return;
        }
    } else if (!has_fn_def && !script_file) {
        free(files.items);
        return;
    }

    for (size_t fi = 0; fi < files.count; fi++) {
        const FileView *fv = &files.items[fi];
        if (!fv->analysis) continue;

        bool is_def_owner = (has_fn_def && strcmp(fv->uri, def_file->uri) == 0);
        int owner_sym_idx = -1;
        if (is_def_owner) {
            owner_sym_idx = (int)(def_sym - fv->analysis->symbols);
        }

        for (size_t ri = 0; ri < fv->analysis->ref_count; ri++) {
            const SymbolRef *r = &fv->analysis->refs[ri];
            if (is_def_owner && r->symbol_index == owner_sym_idx) {
                if (!include_declaration && r->is_definition) continue;
                add_location(out, fv->uri, r->line, r->column, r->line, r->column + r->length, NULL);
            } else if (r->symbol_index < 0) {
                char ref_name[256];
                if (extract_ref_name(fv->text, r, ref_name, sizeof(ref_name)) &&
                    strcmp(ref_name, target_name) == 0) {
                    add_location(out, fv->uri, r->line, r->column, r->line, r->column + r->length, NULL);
                }
            }
        }
    }

    free(files.items);
    sort_and_dedup_locations(out);
}

void workspace_get_completions(Workspace *ws, const char *uri, size_t line, size_t column, CompletionList *out) {
    WorkspaceOpenDoc *doc = workspace_find_doc(ws, uri);
    if (!doc) {
        visitor_get_completions(NULL, "", line, column, out);
        return;
    }

    FileViewList files;
    collect_workspace_files(ws, doc, &files);

    const AnalysisResult **ext_results = NULL;
    size_t ext_count = 0;
    if (files.count > 0) {
        ext_results = malloc(files.count * sizeof(const AnalysisResult *));
        if (ext_results) {
            for (size_t i = 0; i < files.count; i++) {
                const FileView *fv = &files.items[i];
                if (!fv->analysis || strcmp(fv->uri, doc->uri) == 0) continue;
                ext_results[ext_count++] = fv->analysis;
            }
        }
    }

    visitor_get_completions_with_external(
        doc->has_analysis ? &doc->analysis : NULL,
        doc->text ? doc->text : "",
        line,
        column,
        ext_results,
        ext_count,
        out
    );

    free(ext_results);
    free(files.items);
}

void workspace_free_location(WorkspaceLocation *loc) {
    if (!loc) return;
    free(loc->uri);
    free(loc->detail);
    free(loc->doc);
    memset(loc, 0, sizeof(*loc));
}

void workspace_free_locations(WorkspaceLocationList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        workspace_free_location(&list->items[i]);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}
