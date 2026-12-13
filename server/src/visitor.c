#include "visitor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Scope {
    int id;
    struct Scope *parent;
} Scope;

typedef struct {
    AnalysisResult *res;
    Scope *current_scope;
    int next_scope_id;
    int loop_depth;
} Visitor;

static char *str_dup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, s, len + 1);
    return copy;
}

static bool is_builtin_identifier(const char *name) {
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
        "fopen", "fclose", "fread", "fwrite", "load", "save", "exist", "isempty", "isnan", "isinf"
    };
    size_t count = sizeof(BUILTINS) / sizeof(BUILTINS[0]);
    for (size_t i = 0; i < count; i++) {
        if (strcmp(name, BUILTINS[i]) == 0) {
            return true;
        }
    }
    return false;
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

static int add_symbol(AnalysisResult *res, const char *name, const char *detail, SymbolKind kind,
                      int scope_id, size_t line, size_t col, size_t end_line, size_t end_col, bool is_output) {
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

static void visit_function(Visitor *v, const ASTNode *fn) {
    char *sig = build_function_signature(fn);
    int fn_sym = add_symbol(
        v->res,
        fn->data.func.name,
        sig,
        SYMBOL_FUNCTION,
        v->current_scope->id,
        fn->data.func.name_line,
        fn->data.func.name_col,
        fn->end_line,
        fn->end_column,
        false
    );
    free(sig);
    add_ref(v->res, fn_sym, fn->data.func.name_line, fn->data.func.name_col,
            strlen(fn->data.func.name), true);

    Scope fn_scope = {v->next_scope_id++, v->current_scope};
    Scope *prev_scope = v->current_scope;
    v->current_scope = &fn_scope;

    for (size_t i = 0; i < fn->data.func.output_count; i++) {
        ASTIdent *out = &fn->data.func.outputs[i];
        if (strcmp(out->name, "~") == 0) continue;
        int sym_idx = add_symbol(
            v->res, out->name, "output variable", SYMBOL_OUTPUT,
            fn_scope.id, out->line, out->column, out->line, out->column + strlen(out->name), true
        );
        add_ref(v->res, sym_idx, out->line, out->column, strlen(out->name), true);
    }

    for (size_t i = 0; i < fn->data.func.param_count; i++) {
        ASTIdent *param = &fn->data.func.params[i];
        if (strcmp(param->name, "~") == 0) continue;
        int sym_idx = add_symbol(
            v->res, param->name, "parameter", SYMBOL_PARAM,
            fn_scope.id, param->line, param->column, param->line, param->column + strlen(param->name), false
        );
        add_ref(v->res, sym_idx, param->line, param->column, strlen(param->name), true);
    }

    visit_node(v, fn->data.func.body);
    v->current_scope = prev_scope;
}

static void visit_assign_target(Visitor *v, const ASTNode *target) {
    if (!target) return;

    if (target->type == AST_IDENTIFIER) {
        const char *name = target->data.ident.name;
        if (strcmp(name, "~") == 0) return;

        int sym_idx = lookup_symbol(v, name);
        if (sym_idx < 0) {
            sym_idx = add_symbol(
                v->res, name, "variable", SYMBOL_VARIABLE,
                v->current_scope->id, target->line, target->column,
                target->end_line, target->end_column, false
            );
            add_ref(v->res, sym_idx, target->line, target->column, strlen(name), true);
        } else {
            add_ref(v->res, sym_idx, target->line, target->column, strlen(name), false);
        }
    } else if (target->type == AST_CALL) {
        visit_assign_target(v, target->data.call.callee);
        visit_list(v, &target->data.call.args);
    } else if (target->type == AST_MEMBER) {
        visit_assign_target(v, target->data.member.object);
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

        case AST_ASSIGN:
            visit_node(v, node->data.assign.value);
            for (size_t i = 0; i < node->data.assign.targets.count; i++) {
                visit_assign_target(v, node->data.assign.targets.items[i]);
            }
            break;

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
                int sym_idx = lookup_symbol(v, var);
                if (sym_idx < 0) {
                    sym_idx = add_symbol(
                        v->res, var, "loop variable", SYMBOL_VARIABLE,
                        v->current_scope->id, node->line, node->column + 4,
                        node->line, node->column + 4 + strlen(var), false
                    );
                    add_ref(v->res, sym_idx, node->line, node->column + 4, strlen(var), true);
                } else {
                    add_ref(v->res, sym_idx, node->line, node->column + 4, strlen(var), false);
                }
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
                int sym_idx = lookup_symbol(v, callee_name);
                add_ref(v->res, sym_idx, node->data.call.callee->line,
                        node->data.call.callee->column, strlen(callee_name), false);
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

void visitor_analyze(AnalysisResult *res, const Parser *parser, const ASTNode *root) {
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

void visitor_free(AnalysisResult *res) {
    if (!res) return;
    for (size_t i = 0; i < res->symbol_count; i++) {
        free(res->symbols[i].name);
        free(res->symbols[i].detail);
    }
    free(res->symbols);

    free(res->refs);

    for (size_t i = 0; i < res->diagnostic_count; i++) {
        free(res->diagnostics[i].message);
    }
    free(res->diagnostics);

    memset(res, 0, sizeof(AnalysisResult));
}
