#include "visitor.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Scope {
    int id;
    struct Scope *parent;
} Scope;

typedef struct {
    AnalysisResult *res;
    const Parser *parser;
    const ASTNode *root;
    MlangDialect dialect;
    Scope *current_scope;
    int next_scope_id;
    int loop_depth;
} Visitor;

static const char *BUILTINS[] = {
    "nargin", "nargout", "varargin", "varargout",
    "pi", "inf", "Inf", "nan", "NaN", "eps", "i", "j", "true", "false",
    "zeros", "ones", "eye", "rand", "randn", "linspace", "logspace", "meshgrid",
    "size", "length", "numel", "ndims", "reshape", "transpose", "ctranspose",
    "sum", "mean", "std", "var", "min", "max", "abs", "sqrt", "exp", "log", "log10",
    "sin", "cos", "tan", "asin", "acos", "atan", "atan2",
    "svd", "eig", "inv", "pinv", "det", "rank", "norm", "qr", "lu", "chol",
    "fft", "ifft", "conv", "filter",
    "disp", "fprintf", "sprintf", "error", "warning", "assert",
    "plot", "figure", "hold", "grid", "xlabel", "ylabel", "title", "legend", "subplot",
    "fopen", "fclose", "fread", "fwrite", "load", "save", "exist", "isempty", "isnan", "isinf",
    "addpath", "rmpath", "genpath", "fullfile", "fileparts", "pwd",
    "clear", "clc", "close", "cd", "ls", "dir", "which", "help", "doc", "who", "whos"
};

static const char *KEYWORDS[] = {
    "function", "end", "if", "elseif", "else", "for", "while",
    "switch", "case", "otherwise", "try", "catch", "return",
    "break", "continue", "global", "persistent", "classdef",
    "properties", "methods", "events", "endif", "endfor", "endwhile", "endfunction"
};

static char *str_dup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len + 1);
    return copy;
}

static bool is_builtin_identifier(const char *name) {
    size_t count = sizeof(BUILTINS) / sizeof(BUILTINS[0]);
    for (size_t i = 0; i < count; i++) {
        if (strcmp(name, BUILTINS[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_local_func_defined_later(const ASTNode *root, const char *name, size_t call_line) {
    if (!root || root->type != AST_PROGRAM || !name) return false;
    for (size_t i = 0; i < root->data.program.body.count; i++) {
        const ASTNode *stmt = root->data.program.body.items[i];
        if (stmt && stmt->type == AST_FUNCTION &&
            stmt->data.func.name &&
            strcmp(stmt->data.func.name, name) == 0 &&
            stmt->data.func.name_line > call_line) {
            return true;
        }
    }
    return false;
}

static const char *op_symbol(TokenType op) {
    switch (op) {
        case TOKEN_PLUS: return "+";
        case TOKEN_MINUS: return "-";
        case TOKEN_STAR: return "*";
        case TOKEN_DOT_STAR: return ".*";
        case TOKEN_SLASH: return "/";
        case TOKEN_DOT_SLASH: return "./";
        case TOKEN_BACKSLASH: return "\\";
        case TOKEN_DOT_BACKSLASH: return ".\\";
        case TOKEN_CARET: return "^";
        case TOKEN_DOT_CARET: return ".^";
        case TOKEN_EQ: return "==";
        case TOKEN_NEQ: return "~=";
        case TOKEN_LT: return "<";
        case TOKEN_LTE: return "<=";
        case TOKEN_GT: return ">";
        case TOKEN_GTE: return ">=";
        case TOKEN_AND: return "&";
        case TOKEN_AND_AND: return "&&";
        case TOKEN_OR: return "|";
        case TOKEN_OR_OR: return "||";
        case TOKEN_NOT: return "~";
        case TOKEN_COLON: return ":";
        default: return "?";
    }
}

static void format_expr_buf(const ASTNode *node, char *buf, size_t cap, size_t *off) {
    if (!node || *off + 1 >= cap) return;

    switch (node->type) {
        case AST_NUMBER:
        case AST_STRING:
            *off += (size_t)snprintf(buf + *off, cap - *off, "%s", node->data.literal.raw);
            break;
        case AST_IDENTIFIER:
            *off += (size_t)snprintf(buf + *off, cap - *off, "%s", node->data.ident.name);
            break;
        case AST_UNARY:
            *off += (size_t)snprintf(buf + *off, cap - *off, "%s", op_symbol(node->data.unary.op));
            format_expr_buf(node->data.unary.operand, buf, cap, off);
            break;
        case AST_POSTFIX:
            format_expr_buf(node->data.postfix.operand, buf, cap, off);
            *off += (size_t)snprintf(buf + *off, cap - *off, "'");
            break;
        case AST_BINARY:
            format_expr_buf(node->data.binary.left, buf, cap, off);
            if (node->data.binary.op == TOKEN_COLON) {
                *off += (size_t)snprintf(buf + *off, cap - *off, ":");
            } else {
                *off += (size_t)snprintf(buf + *off, cap - *off, " %s ", op_symbol(node->data.binary.op));
            }
            format_expr_buf(node->data.binary.right, buf, cap, off);
            break;
        case AST_CALL:
            format_expr_buf(node->data.call.callee, buf, cap, off);
            *off += (size_t)snprintf(buf + *off, cap - *off, "(");
            for (size_t i = 0; i < node->data.call.args.count; i++) {
                format_expr_buf(node->data.call.args.items[i], buf, cap, off);
                if (i + 1 < node->data.call.args.count) {
                    *off += (size_t)snprintf(buf + *off, cap - *off, ", ");
                }
            }
            *off += (size_t)snprintf(buf + *off, cap - *off, ")");
            break;
        case AST_MEMBER:
            format_expr_buf(node->data.member.object, buf, cap, off);
            *off += (size_t)snprintf(buf + *off, cap - *off, ".%s", node->data.member.field);
            break;
        case AST_MATRIX:
        case AST_CELL: {
            char open_ch = node->type == AST_MATRIX ? '[' : '{';
            char close_ch = node->type == AST_MATRIX ? ']' : '}';
            *off += (size_t)snprintf(buf + *off, cap - *off, "%c", open_ch);
            for (size_t r = 0; r < node->data.container.rows.count; r++) {
                const ASTNode *row = node->data.container.rows.items[r];
                for (size_t c = 0; c < row->data.block.stmts.count; c++) {
                    format_expr_buf(row->data.block.stmts.items[c], buf, cap, off);
                    if (c + 1 < row->data.block.stmts.count) {
                        *off += (size_t)snprintf(buf + *off, cap - *off, ", ");
                    }
                }
                if (r + 1 < node->data.container.rows.count) {
                    *off += (size_t)snprintf(buf + *off, cap - *off, "; ");
                }
            }
            *off += (size_t)snprintf(buf + *off, cap - *off, "%c", close_ch);
            break;
        }
        default:
            break;
    }
}

static char *format_assignment_detail(const char *name, const ASTNode *rhs) {
    if (!rhs) return str_dup("variable");
    char expr_buf[256] = {0};
    size_t off = 0;
    format_expr_buf(rhs, expr_buf, sizeof(expr_buf), &off);
    if (expr_buf[0] == '\0') return str_dup("variable");

    char full[320];
    snprintf(full, sizeof(full), "%s = %s", name, expr_buf);
    return str_dup(full);
}

static void add_diagnostic(AnalysisResult *res, DiagnosticSeverity sev, const char *msg,
                           size_t line, size_t col, size_t end_line, size_t end_col) {
    if (res->diagnostic_count >= res->diagnostic_capacity) {
        size_t new_cap = res->diagnostic_capacity == 0 ? 8 : res->diagnostic_capacity * 2;
        Diagnostic *new_diags = realloc(res->diagnostics, new_cap * sizeof(Diagnostic));
        if (!new_diags) return;
        res->diagnostics = new_diags;
        res->diagnostic_capacity = new_cap;
    }
    Diagnostic *d = &res->diagnostics[res->diagnostic_count++];
    d->severity = sev;
    d->message = str_dup(msg);
    d->line = line;
    d->column = col;
    d->end_line = end_line;
    d->end_column = end_col;
}

static int add_symbol(AnalysisResult *res, const char *name, const char *detail, const char *doc,
                      SymbolKind kind, int scope_id, size_t line, size_t col,
                      size_t end_line, size_t end_col, bool is_output) {
    if (res->symbol_count >= res->symbol_capacity) {
        size_t new_cap = res->symbol_capacity == 0 ? 16 : res->symbol_capacity * 2;
        Symbol *new_syms = realloc(res->symbols, new_cap * sizeof(Symbol));
        if (!new_syms) return -1;
        res->symbols = new_syms;
        res->symbol_capacity = new_cap;
    }
    int idx = (int)res->symbol_count++;
    Symbol *sym = &res->symbols[idx];
    sym->name = str_dup(name);
    sym->detail = str_dup(detail ? detail : "");
    sym->doc = doc ? str_dup(doc) : NULL;
    sym->kind = kind;
    sym->scope_id = scope_id;
    sym->line = line;
    sym->column = col;
    sym->end_line = end_line;
    sym->end_column = end_col;
    sym->ref_count = 0;
    sym->is_output = is_output;
    return idx;
}

static void add_ref(AnalysisResult *res, int symbol_index, size_t line, size_t col, size_t len, bool is_def) {
    if (res->ref_count >= res->ref_capacity) {
        size_t new_cap = res->ref_capacity == 0 ? 32 : res->ref_capacity * 2;
        SymbolRef *new_refs = realloc(res->refs, new_cap * sizeof(SymbolRef));
        if (!new_refs) return;
        res->refs = new_refs;
        res->ref_capacity = new_cap;
    }
    SymbolRef *ref = &res->refs[res->ref_count++];
    ref->symbol_index = symbol_index;
    ref->line = line;
    ref->column = col;
    ref->length = len;
    ref->is_definition = is_def;

    if (symbol_index >= 0 && (size_t)symbol_index < res->symbol_count && !is_def) {
        res->symbols[symbol_index].ref_count++;
    }
}

static int lookup_symbol(const Visitor *v, const char *name) {
    for (Scope *s = v->current_scope; s != NULL; s = s->parent) {
        for (size_t i = 0; i < v->res->symbol_count; i++) {
            if (v->res->symbols[i].scope_id == s->id &&
                strcmp(v->res->symbols[i].name, name) == 0) {
                return (int)i;
            }
        }
    }
    return -1;
}

static char *build_function_signature(const ASTNode *fn) {
    char buf[512];
    size_t off = 0;
    off += (size_t)snprintf(buf + off, sizeof(buf) - off, "function ");

    if (fn->data.func.output_count > 0) {
        if (fn->data.func.output_count > 1) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "[");
        }
        for (size_t i = 0; i < fn->data.func.output_count; i++) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "%s%s",
                                    fn->data.func.outputs[i].name,
                                    i + 1 < fn->data.func.output_count ? ", " : "");
        }
        if (fn->data.func.output_count > 1) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "]");
        }
        off += (size_t)snprintf(buf + off, sizeof(buf) - off, " = ");
    }

    off += (size_t)snprintf(buf + off, sizeof(buf) - off, "%s(", fn->data.func.name);
    for (size_t i = 0; i < fn->data.func.param_count; i++) {
        off += (size_t)snprintf(buf + off, sizeof(buf) - off, "%s%s",
                                fn->data.func.params[i].name,
                                i + 1 < fn->data.func.param_count ? ", " : "");
    }
    snprintf(buf + off, sizeof(buf) - off, ")");
    return str_dup(buf);
}

static void visit_node(Visitor *v, const ASTNode *node);

static void visit_list(Visitor *v, const ASTNodeList *list) {
    for (size_t i = 0; i < list->count; i++) {
        visit_node(v, list->items[i]);
    }
}

static void doc_append(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    if (!s || n == 0) return;
    if (*len + n + 1 > *cap) {
        size_t new_cap = *cap == 0 ? 128 : *cap * 2;
        while (new_cap < *len + n + 1) new_cap *= 2;
        char *new_buf = realloc(*buf, new_cap);
        if (!new_buf) return;
        *buf = new_buf;
        *cap = new_cap;
    }
    memcpy(*buf + *len, s, n);
    *len += n;
    (*buf)[*len] = '\0';
}

static void doc_append_line(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) {
        n--;
    }
    if (*len > 0) {
        doc_append(buf, len, cap, "\n", 1);
    }
    if (n > 0) {
        doc_append(buf, len, cap, s, n);
    }
}

static void append_cleaned_comment(char **buf, size_t *len, size_t *cap, const CommentToken *c) {
    if (!c || !c->start || c->length == 0) return;
    const char *s = c->start;
    size_t n = c->length;

    bool is_block = false;
    if (n >= 2 && s[0] == '%' && s[1] == '{') {
        size_t k = 2;
        while (k < n && (s[k] == ' ' || s[k] == '\t')) k++;
        if (k == n || s[k] == '\n' || s[k] == '\r') {
            is_block = true;
        }
    }

    if (is_block) {
        size_t start = 2;
        while (start < n && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r')) start++;
        if (start < n && s[start] == '\n') start++;

        size_t end = n;
        if (end >= start + 2 && s[end - 2] == '%' && s[end - 1] == '}') {
            end -= 2;
            while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) end--;
            if (end > start && s[end - 1] == '\n') end--;
            if (end > start && s[end - 1] == '\r') end--;
        }

        size_t min_indent = (size_t)-1;
        size_t pos = start;
        while (pos < end) {
            size_t line_end = pos;
            while (line_end < end && s[line_end] != '\n') line_end++;
            size_t trimmed_end = line_end;
            while (trimmed_end > pos && (s[trimmed_end - 1] == ' ' || s[trimmed_end - 1] == '\t' || s[trimmed_end - 1] == '\r')) {
                trimmed_end--;
            }
            if (trimmed_end > pos) {
                size_t indent = 0;
                while (pos + indent < trimmed_end && (s[pos + indent] == ' ' || s[pos + indent] == '\t')) {
                    indent++;
                }
                if (indent < min_indent) min_indent = indent;
            }
            pos = line_end + 1;
        }
        if (min_indent == (size_t)-1) min_indent = 0;

        pos = start;
        while (pos < end) {
            size_t line_end = pos;
            while (line_end < end && s[line_end] != '\n') line_end++;
            size_t line_len = line_end - pos;
            size_t skip = min_indent < line_len ? min_indent : line_len;
            doc_append_line(buf, len, cap, s + pos + skip, line_len - skip);
            pos = line_end + 1;
        }
        return;
    }

    size_t skip = 0;
    if (s[0] == '%') {
        while (skip < n && s[skip] == '%') skip++;
    } else if (s[0] == '#') {
        while (skip < n && s[skip] == '#') skip++;
    }
    if (skip < n && (s[skip] == ' ' || s[skip] == '\t')) {
        skip++;
    }
    doc_append_line(buf, len, cap, s + skip, n - skip);
}

static char *extract_function_doc(const Visitor *v, const ASTNode *fn) {
    if (!v || !v->parser || v->parser->comment_count == 0 || !fn) return NULL;
    const CommentToken *comments = v->parser->comments;
    size_t count = v->parser->comment_count;

    char *buf = NULL;
    size_t len = 0;
    size_t cap = 0;

    if (fn->line > 0) {
        size_t top_end = count;
        size_t top_start = count;
        size_t expected_end = fn->line - 1;

        for (size_t i = count; i > 0; i--) {
            const CommentToken *c = &comments[i - 1];
            if (c->end_line > expected_end) continue;
            if (c->end_line < expected_end || !c->standalone) break;
            if (top_end == count) top_end = i;
            top_start = i - 1;
            if (c->line == 0) break;
            expected_end = c->line - 1;
        }

        for (size_t i = top_start; i < top_end; i++) {
            append_cleaned_comment(&buf, &len, &cap, &comments[i]);
        }
    }

    size_t expected_start = fn->data.func.header_end_line + 1;
    size_t limit_line = fn->end_line;
    if (fn->data.func.body && fn->data.func.body->data.block.stmts.count > 0) {
        limit_line = fn->data.func.body->data.block.stmts.items[0]->line;
    }

    for (size_t i = 0; i < count; i++) {
        const CommentToken *c = &comments[i];
        if (c->line < expected_start) continue;
        if (c->line > expected_start || !c->standalone) break;
        if (c->end_line >= limit_line) break;
        append_cleaned_comment(&buf, &len, &cap, c);
        expected_start = c->end_line + 1;
    }

    if (len == 0) {
        free(buf);
        return NULL;
    }
    return buf;
}

static void visit_function(Visitor *v, const ASTNode *fn) {
    int fn_scope_id = v->next_scope_id++;
    char *sig = build_function_signature(fn);
    char *doc = extract_function_doc(v, fn);
    int fn_sym = add_symbol(
        v->res,
        fn->data.func.name,
        sig,
        doc,
        SYMBOL_FUNCTION,
        v->current_scope->id,
        fn->data.func.name_line,
        fn->data.func.name_col,
        fn->end_line,
        fn->end_column,
        false
    );
    free(sig);
    free(doc);
    add_ref(v->res, fn_sym, fn->data.func.name_line, fn->data.func.name_col,
            strlen(fn->data.func.name), true);

    Scope fn_scope = {fn_scope_id, v->current_scope};
    Scope *prev_scope = v->current_scope;
    v->current_scope = &fn_scope;

    for (size_t i = 0; i < fn->data.func.output_count; i++) {
        ASTIdent *out = &fn->data.func.outputs[i];
        if (strcmp(out->name, "~") == 0) continue;
        int sym_idx = add_symbol(
            v->res, out->name, "output variable", NULL, SYMBOL_OUTPUT,
            fn_scope.id, out->line, out->column, out->line, out->column + strlen(out->name), true
        );
        add_ref(v->res, sym_idx, out->line, out->column, strlen(out->name), true);
    }

    for (size_t i = 0; i < fn->data.func.param_count; i++) {
        ASTIdent *param = &fn->data.func.params[i];
        if (strcmp(param->name, "~") == 0) continue;
        int sym_idx = add_symbol(
            v->res, param->name, "parameter", NULL, SYMBOL_PARAM,
            fn_scope.id, param->line, param->column, param->line, param->column + strlen(param->name), false
        );
        add_ref(v->res, sym_idx, param->line, param->column, strlen(param->name), true);
    }

    visit_node(v, fn->data.func.body);
    v->current_scope = prev_scope;
}

static void visit_assign_target(Visitor *v, const ASTNode *target, const ASTNode *rhs, bool is_multi_target) {
    if (!target) return;

    if (target->type == AST_IDENTIFIER) {
        const char *name = target->data.ident.name;
        if (strcmp(name, "~") == 0) return;

        int sym_idx = lookup_symbol(v, name);
        char *detail = is_multi_target ? str_dup("variable") : format_assignment_detail(name, rhs);

        if (sym_idx < 0) {
            sym_idx = add_symbol(
                v->res, name, detail, NULL, SYMBOL_VARIABLE,
                v->current_scope->id, target->line, target->column,
                target->end_line, target->end_column, false
            );
            add_ref(v->res, sym_idx, target->line, target->column, strlen(name), true);
        } else {
            if (!is_multi_target && detail && strcmp(detail, "variable") != 0 &&
                v->res->symbols[sym_idx].kind != SYMBOL_PARAM) {
                free(v->res->symbols[sym_idx].detail);
                v->res->symbols[sym_idx].detail = str_dup(detail);
            }
            add_ref(v->res, sym_idx, target->line, target->column, strlen(name), false);
        }
        free(detail);
    } else if (target->type == AST_CALL) {
        visit_assign_target(v, target->data.call.callee, NULL, true);
        visit_list(v, &target->data.call.args);
    } else if (target->type == AST_MEMBER) {
        visit_assign_target(v, target->data.member.object, NULL, true);
    } else {
        visit_node(v, target);
    }
}

static void visit_node(Visitor *v, const ASTNode *node) {
    if (!node) return;

    switch (node->type) {
        case AST_PROGRAM:
            visit_list(v, &node->data.program.body);
            break;

        case AST_FUNCTION:
            visit_function(v, node);
            break;

        case AST_BLOCK:
            visit_list(v, &node->data.block.stmts);
            break;

        case AST_ASSIGN: {
            visit_node(v, node->data.assign.value);
            bool is_multi = node->data.assign.targets.count > 1;
            for (size_t i = 0; i < node->data.assign.targets.count; i++) {
                visit_assign_target(v, node->data.assign.targets.items[i], node->data.assign.value, is_multi);
            }
            break;
        }

        case AST_EXPR_STMT:
            visit_node(v, node->data.expr_stmt.expr);
            break;

        case AST_IF:
            visit_node(v, node->data.if_stmt.cond);
            visit_node(v, node->data.if_stmt.then_branch);
            visit_node(v, node->data.if_stmt.else_branch);
            break;

        case AST_FOR: {
            const char *var = node->data.for_stmt.var_name;
            visit_node(v, node->data.for_stmt.iter);
            if (var) {
                char *detail = format_assignment_detail(var, node->data.for_stmt.iter);
                int sym_idx = lookup_symbol(v, var);
                if (sym_idx < 0) {
                    sym_idx = add_symbol(
                        v->res, var, detail, NULL, SYMBOL_VARIABLE,
                        v->current_scope->id, node->line, node->column + 4,
                        node->line, node->column + 4 + strlen(var), false
                    );
                    add_ref(v->res, sym_idx, node->line, node->column + 4, strlen(var), true);
                } else {
                    add_ref(v->res, sym_idx, node->line, node->column + 4, strlen(var), false);
                }
                free(detail);
            }
            v->loop_depth++;
            visit_node(v, node->data.for_stmt.body);
            v->loop_depth--;
            break;
        }

        case AST_WHILE:
            visit_node(v, node->data.while_stmt.cond);
            v->loop_depth++;
            visit_node(v, node->data.while_stmt.body);
            v->loop_depth--;
            break;

        case AST_BREAK:
        case AST_CONTINUE:
            if (v->loop_depth == 0) {
                add_diagnostic(
                    v->res, DIAG_ERROR,
                    node->type == AST_BREAK ? "'break' used outside of a loop" : "'continue' used outside of a loop",
                    node->line, node->column, node->end_line, node->end_column
                );
            }
            break;

        case AST_RETURN:
            break;

        case AST_IDENTIFIER: {
            const char *name = node->data.ident.name;
            if (strcmp(name, ":") == 0 || strcmp(name, "end") == 0) break;

            int sym_idx = lookup_symbol(v, name);
            add_ref(v->res, sym_idx, node->line, node->column, strlen(name), false);

            if (sym_idx < 0 && !is_builtin_identifier(name)) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Undefined identifier '%s'", name);
                add_diagnostic(v->res, DIAG_WARNING, msg, node->line, node->column,
                               node->end_line, node->end_column);
            }
            break;
        }

        case AST_BINARY:
            visit_node(v, node->data.binary.left);
            visit_node(v, node->data.binary.right);
            break;

        case AST_UNARY:
            visit_node(v, node->data.unary.operand);
            break;

        case AST_POSTFIX:
            visit_node(v, node->data.postfix.operand);
            break;

        case AST_CALL:
            if (node->data.call.callee && node->data.call.callee->type == AST_IDENTIFIER) {
                const char *callee_name = node->data.call.callee->data.ident.name;
                size_t call_line = node->data.call.callee->line;
                size_t call_col = node->data.call.callee->column;
                size_t call_len = strlen(callee_name);
                int sym_idx = lookup_symbol(v, callee_name);
                add_ref(v->res, sym_idx, call_line, call_col, call_len, false);

                if (sym_idx < 0 && v->dialect == MLANG_DIALECT_OCTAVE &&
                    is_local_func_defined_later(v->root, callee_name, call_line)) {
                    char msg[256];
                    snprintf(msg, sizeof(msg),
                             "'%s' undefined near line %zu (Octave requires local functions to be defined before use)",
                             callee_name, call_line + 1);
                    add_diagnostic(v->res, DIAG_ERROR, msg, call_line, call_col, call_line, call_col + call_len);
                }
            } else {
                visit_node(v, node->data.call.callee);
            }
            visit_list(v, &node->data.call.args);
            break;

        case AST_MEMBER:
            visit_node(v, node->data.member.object);
            break;

        case AST_MATRIX:
        case AST_CELL:
            visit_list(v, &node->data.container.rows);
            break;

        default:
            break;
    }
}

void visitor_analyze_with_dialect(AnalysisResult *res, const Parser *parser, const ASTNode *root, MlangDialect dialect) {
    memset(res, 0, sizeof(AnalysisResult));

    if (parser) {
        for (size_t i = 0; i < parser->error_count; i++) {
            const ParseError *err = &parser->errors[i];
            add_diagnostic(res, DIAG_ERROR, err->message, err->line, err->column,
                           err->line, err->column + 1);
        }
    }

    Scope root_scope = {0, NULL};
    Visitor v = {
        .res = res,
        .parser = parser,
        .root = root,
        .dialect = dialect,
        .current_scope = &root_scope,
        .next_scope_id = 1,
        .loop_depth = 0,
    };

    visit_node(&v, root);

    for (size_t i = 0; i < res->symbol_count; i++) {
        const Symbol *sym = &res->symbols[i];
        if (sym->ref_count == 0 && (sym->kind == SYMBOL_VARIABLE || sym->kind == SYMBOL_OUTPUT)) {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     sym->is_output ? "Output variable '%s' is never assigned" : "Unused variable '%s'",
                     sym->name);
            add_diagnostic(res, DIAG_WARNING, msg, sym->line, sym->column,
                           sym->line, sym->column + strlen(sym->name));
        }
    }
}

void visitor_analyze(AnalysisResult *res, const Parser *parser, const ASTNode *root) {
    visitor_analyze_with_dialect(res, parser, root, MLANG_DIALECT_OCTAVE);
}

const Symbol *visitor_find_definition(const AnalysisResult *res, size_t line, size_t column) {
    if (!res) return NULL;
    for (size_t i = 0; i < res->ref_count; i++) {
        const SymbolRef *ref = &res->refs[i];
        if (ref->line == line && column >= ref->column && column <= ref->column + ref->length) {
            if (ref->symbol_index >= 0 && (size_t)ref->symbol_index < res->symbol_count) {
                return &res->symbols[ref->symbol_index];
            }
            return NULL;
        }
    }
    return NULL;
}

void visitor_find_references(const AnalysisResult *res, size_t line, size_t column, bool include_declaration, ReferenceList *out) {
    memset(out, 0, sizeof(ReferenceList));
    if (!res) return;

    int target_sym = -1;
    for (size_t i = 0; i < res->ref_count; i++) {
        const SymbolRef *ref = &res->refs[i];
        if (ref->line == line && column >= ref->column && column <= ref->column + ref->length) {
            target_sym = ref->symbol_index;
            break;
        }
    }

    if (target_sym < 0 || (size_t)target_sym >= res->symbol_count) {
        return;
    }

    for (size_t i = 0; i < res->ref_count; i++) {
        const SymbolRef *ref = &res->refs[i];
        if (ref->symbol_index != target_sym) continue;
        if (!include_declaration && ref->is_definition) continue;

        if (out->count >= out->capacity) {
            size_t new_cap = out->capacity == 0 ? 8 : out->capacity * 2;
            SymbolRef *new_items = realloc(out->items, new_cap * sizeof(SymbolRef));
            if (!new_items) return;
            out->items = new_items;
            out->capacity = new_cap;
        }
        out->items[out->count++] = *ref;
    }
}

void visitor_free_references(ReferenceList *list) {
    if (!list) return;
    free(list->items);
    memset(list, 0, sizeof(ReferenceList));
}

static void extract_prefix(const char *src, size_t line, size_t column, char *out_buf, size_t buf_size) {
    out_buf[0] = '\0';
    if (!src || buf_size == 0) return;

    size_t cur_line = 0;
    size_t idx = 0;
    while (src[idx] != '\0' && cur_line < line) {
        if (src[idx] == '\n') cur_line++;
        idx++;
    }

    size_t line_start = idx;
    size_t cur_col = 0;
    while (src[idx] != '\0' && src[idx] != '\n' && cur_col < column) {
        idx++;
        cur_col++;
    }

    size_t word_end = idx;
    size_t word_start = word_end;
    while (word_start > line_start) {
        unsigned char c = (unsigned char)src[word_start - 1];
        if (isalnum(c) || c == '_') {
            word_start--;
        } else {
            break;
        }
    }

    size_t len = word_end - word_start;
    if (len >= buf_size) len = buf_size - 1;
    memcpy(out_buf, src + word_start, len);
    out_buf[len] = '\0';
}

static int find_active_scope(const AnalysisResult *res, size_t line) {
    int fn_ordinal = 0;
    for (size_t i = 0; i < res->symbol_count; i++) {
        const Symbol *sym = &res->symbols[i];
        if (sym->kind == SYMBOL_FUNCTION) {
            fn_ordinal++;
            if (line >= sym->line && line <= sym->end_line) {
                return fn_ordinal;
            }
        }
    }
    return 0;
}

static bool has_completion(const CompletionList *list, const char *label) {
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].label, label) == 0) {
            return true;
        }
    }
    return false;
}

static void add_completion(CompletionList *list, const char *label, const char *detail, const char *doc, CompletionKind kind) {
    if (has_completion(list, label)) return;
    if (list->count >= list->capacity) {
        size_t new_cap = list->capacity == 0 ? 32 : list->capacity * 2;
        CompletionItem *new_items = realloc(list->items, new_cap * sizeof(CompletionItem));
        if (!new_items) return;
        list->items = new_items;
        list->capacity = new_cap;
    }
    CompletionItem *item = &list->items[list->count++];
    item->label = str_dup(label);
    item->detail = str_dup(detail ? detail : "");
    item->documentation = doc ? str_dup(doc) : NULL;
    item->kind = kind;
}

char *visitor_format_markdown(const char *detail, const char *doc) {
    bool has_detail = detail && detail[0] != '\0';
    bool has_doc = doc && doc[0] != '\0';
    if (!has_detail && !has_doc) return NULL;

    size_t dlen = has_detail ? strlen(detail) : 0;
    size_t clen = has_doc ? strlen(doc) : 0;
    size_t total = (has_detail ? dlen + 16 : 0) + (has_doc ? clen + 4 : 0) + 1;
    char *out = malloc(total);
    if (!out) return NULL;

    if (has_detail && has_doc) {
        snprintf(out, total, "```matlab\n%s\n```\n\n%s", detail, doc);
    } else if (has_detail) {
        snprintf(out, total, "```matlab\n%s\n```", detail);
    } else {
        snprintf(out, total, "%s", doc);
    }
    return out;
}

static void add_symbol_completion(CompletionList *out, const Symbol *sym) {
    CompletionKind kind = (sym->kind == SYMBOL_FUNCTION) ? COMPLETION_FUNCTION : COMPLETION_VARIABLE;
    char *doc_str = visitor_format_markdown(sym->detail, sym->doc);
    add_completion(out, sym->name, sym->detail, doc_str, kind);
    free(doc_str);
}

void visitor_get_completions_with_external(const AnalysisResult *res, const char *src, size_t line, size_t column,
                                           const AnalysisResult *const *external_results, size_t external_count,
                                           CompletionList *out) {
    memset(out, 0, sizeof(CompletionList));

    char prefix[128];
    extract_prefix(src, line, column, prefix, sizeof(prefix));
    size_t prefix_len = strlen(prefix);

    int active_scope = res ? find_active_scope(res, line) : 0;

    if (res) {
        for (size_t i = 0; i < res->symbol_count; i++) {
            const Symbol *sym = &res->symbols[i];
            bool visible = (sym->kind == SYMBOL_FUNCTION) ||
                           (sym->scope_id == 0) ||
                           (sym->scope_id == active_scope);
            if (!visible) continue;
            if (prefix_len > 0 && strncmp(sym->name, prefix, prefix_len) != 0) continue;
            add_symbol_completion(out, sym);
        }
    }

    if (external_results) {
        for (size_t ei = 0; ei < external_count; ei++) {
            const AnalysisResult *ext = external_results[ei];
            if (!ext) continue;
            for (size_t i = 0; i < ext->symbol_count; i++) {
                const Symbol *sym = &ext->symbols[i];
                if (sym->kind != SYMBOL_FUNCTION || sym->scope_id != 0) continue;
                if (prefix_len > 0 && strncmp(sym->name, prefix, prefix_len) != 0) continue;
                add_symbol_completion(out, sym);
            }
        }
    }

    size_t kw_count = sizeof(KEYWORDS) / sizeof(KEYWORDS[0]);
    for (size_t i = 0; i < kw_count; i++) {
        if (prefix_len > 0 && strncmp(KEYWORDS[i], prefix, prefix_len) != 0) continue;
        add_completion(out, KEYWORDS[i], "keyword", NULL, COMPLETION_KEYWORD);
    }

    size_t bi_count = sizeof(BUILTINS) / sizeof(BUILTINS[0]);
    for (size_t i = 0; i < bi_count; i++) {
        if (prefix_len > 0 && strncmp(BUILTINS[i], prefix, prefix_len) != 0) continue;
        add_completion(out, BUILTINS[i], "built-in", NULL, COMPLETION_FUNCTION);
    }
}

void visitor_get_completions(const AnalysisResult *res, const char *src, size_t line, size_t column, CompletionList *out) {
    visitor_get_completions_with_external(res, src, line, column, NULL, 0, out);
}

void visitor_free_completions(CompletionList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].label);
        free(list->items[i].detail);
        free(list->items[i].documentation);
    }
    free(list->items);
    memset(list, 0, sizeof(CompletionList));
}

void visitor_free(AnalysisResult *res) {
    if (!res) return;
    for (size_t i = 0; i < res->symbol_count; i++) {
        free(res->symbols[i].name);
        free(res->symbols[i].detail);
        free(res->symbols[i].doc);
    }
    free(res->symbols);

    free(res->refs);

    for (size_t i = 0; i < res->diagnostic_count; i++) {
        free(res->diagnostics[i].message);
    }
    free(res->diagnostics);

    memset(res, 0, sizeof(AnalysisResult));
}
