#ifndef VISITOR_H
#define VISITOR_H

#include "config.h"
#include "parser.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    SYMBOL_FUNCTION = 0,
    SYMBOL_VARIABLE,
    SYMBOL_PARAM,
    SYMBOL_OUTPUT
} SymbolKind;

typedef enum {
    DIAG_ERROR = 1,
    DIAG_WARNING = 2,
    DIAG_INFO = 3,
    DIAG_HINT = 4
} DiagnosticSeverity;

typedef enum {
    COMPLETION_FUNCTION = 3,
    COMPLETION_VARIABLE = 6,
    COMPLETION_KEYWORD = 14
} CompletionKind;

typedef struct {
    char *label;
    char *detail;
    char *documentation;
    CompletionKind kind;
} CompletionItem;

typedef struct {
    CompletionItem *items;
    size_t count;
    size_t capacity;
} CompletionList;

typedef struct {
    char *name;
    char *detail;
    char *doc;
    SymbolKind kind;
    int scope_id;
    size_t line;
    size_t column;
    size_t end_line;
    size_t end_column;
    size_t ref_count;
    bool is_output;
} Symbol;

typedef struct {
    int symbol_index;
    size_t line;
    size_t column;
    size_t length;
    bool is_definition;
} SymbolRef;

typedef struct {
    SymbolRef *items;
    size_t count;
    size_t capacity;
} ReferenceList;

typedef struct {
    DiagnosticSeverity severity;
    char *message;
    size_t line;
    size_t column;
    size_t end_line;
    size_t end_column;
} Diagnostic;

typedef struct {
    Symbol *symbols;
    size_t symbol_count;
    size_t symbol_capacity;

    SymbolRef *refs;
    size_t ref_count;
    size_t ref_capacity;

    Diagnostic *diagnostics;
    size_t diagnostic_count;
    size_t diagnostic_capacity;
} AnalysisResult;

void visitor_analyze(AnalysisResult *res, const Parser *parser, const ASTNode *root);
void visitor_analyze_with_dialect(AnalysisResult *res, const Parser *parser, const ASTNode *root, MlangDialect dialect);
const Symbol *visitor_find_definition(const AnalysisResult *res, size_t line, size_t column);
void visitor_find_references(const AnalysisResult *res, size_t line, size_t column, bool include_declaration, ReferenceList *out);
void visitor_free_references(ReferenceList *list);
void visitor_get_completions(const AnalysisResult *res, const char *src, size_t line, size_t column, CompletionList *out);
void visitor_get_completions_with_external(const AnalysisResult *res, const char *src, size_t line, size_t column,
                                           const AnalysisResult *const *external_results, size_t external_count,
                                           CompletionList *out);
void visitor_free_completions(CompletionList *list);
char *visitor_format_markdown(const char *detail, const char *doc);
void visitor_free(AnalysisResult *res);

#endif
