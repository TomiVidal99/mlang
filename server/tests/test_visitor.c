#include "visitor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSERT_TRUE(cond, msg)                                                 \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg));  \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

static void test_symbols_and_goto_definition(void) {
    const char *code =
        "function [y, z] = compute(A, scale)\n"
        "  temp = A' * scale;\n"
        "  y = sum(temp);\n"
        "  z = y + 1;\n"
        "end\n";

    Parser p;
    parser_init(&p, code);
    ASTNode *prog = parser_parse(&p);

    AnalysisResult res;
    visitor_analyze(&res, &p, prog);

    ASSERT_TRUE(res.diagnostic_count == 0, "Expected 0 diagnostics on valid function");
    ASSERT_TRUE(res.symbol_count == 6, "Expected 6 symbols: compute, y, z, A, scale, temp");

    ASSERT_TRUE(res.symbols[0].kind == SYMBOL_FUNCTION, "Symbol 0 should be SYMBOL_FUNCTION");
    ASSERT_TRUE(strcmp(res.symbols[0].name, "compute") == 0, "Symbol 0 name should be 'compute'");
    ASSERT_TRUE(strcmp(res.symbols[0].detail, "function [y, z] = compute(A, scale)") == 0,
                "Function signature detail mismatch");

    const Symbol *def_scale = visitor_find_definition(&res, 1, 14);
    ASSERT_TRUE(def_scale != NULL, "Should find definition for 'scale' on line 1");
    ASSERT_TRUE(strcmp(def_scale->name, "scale") == 0, "Definition should be 'scale'");
    ASSERT_TRUE(def_scale->kind == SYMBOL_PARAM, "'scale' should be SYMBOL_PARAM");
    ASSERT_TRUE(def_scale->line == 0 && def_scale->column == 29, "'scale' param position mismatch");

    const Symbol *def_temp = visitor_find_definition(&res, 2, 10);
    ASSERT_TRUE(def_temp != NULL, "Should find definition for 'temp' on line 2");
    ASSERT_TRUE(strcmp(def_temp->name, "temp") == 0, "Definition should be 'temp'");
    ASSERT_TRUE(def_temp->line == 1 && def_temp->column == 2, "'temp' declaration position mismatch");

    visitor_free(&res);
    ast_free(prog);
    parser_free(&p);
}

static void test_semantic_diagnostics(void) {
    const char *code =
        "function out = buggy(x)\n"
        "  unused_var = 10;\n"
        "  break;\n"
        "  z = unknown_var + x;\n"
        "end\n";

    Parser p;
    parser_init(&p, code);
    ASTNode *prog = parser_parse(&p);

    AnalysisResult res;
    visitor_analyze(&res, &p, prog);

    bool found_break_err = false;
    bool found_unused_warn = false;
    bool found_undef_warn = false;
    bool found_unassigned_out = false;

    for (size_t i = 0; i < res.diagnostic_count; i++) {
        const Diagnostic *d = &res.diagnostics[i];
        if (strstr(d->message, "'break' used outside of a loop")) found_break_err = true;
        if (strstr(d->message, "Unused variable 'unused_var'")) found_unused_warn = true;
        if (strstr(d->message, "Undefined identifier 'unknown_var'")) found_undef_warn = true;
        if (strstr(d->message, "Output variable 'out' is never assigned")) found_unassigned_out = true;
    }

    ASSERT_TRUE(found_break_err, "Expected diagnostic for 'break' outside loop");
    ASSERT_TRUE(found_unused_warn, "Expected diagnostic for unused variable");
    ASSERT_TRUE(found_undef_warn, "Expected diagnostic for undefined identifier");
    ASSERT_TRUE(found_unassigned_out, "Expected diagnostic for unassigned output variable");

    visitor_free(&res);
    ast_free(prog);
    parser_free(&p);
}

static void test_find_references(void) {
    const char *code =
        "function y = scale_vec(x)\n"
        "  y = x * 2;\n"
        "  y = y + x;\n"
        "end\n";

    Parser p;
    parser_init(&p, code);
    ASTNode *prog = parser_parse(&p);

    AnalysisResult res;
    visitor_analyze(&res, &p, prog);

    ReferenceList all_refs;
    visitor_find_references(&res, 0, 23, true, &all_refs);
    ASSERT_TRUE(all_refs.count == 3, "Expected 3 references to 'x' including declaration");
    visitor_free_references(&all_refs);

    ReferenceList usage_refs;
    visitor_find_references(&res, 1, 6, false, &usage_refs);
    ASSERT_TRUE(usage_refs.count == 2, "Expected 2 usage references to 'x' excluding declaration");
    visitor_free_references(&usage_refs);

    visitor_free(&res);
    ast_free(prog);
    parser_free(&p);
}

static void test_function_doc_comments(void) {
    const char *code =
        "% Detached file header\n"
        "\n"
        "% Compute scaled output.\n"
        "% Multi-line top doc.\n"
        "function y = top_doc(x)\n"
        "  y = x * 2;\n"
        "end\n"
        "\n"
        "function y = below_doc(x)\n"
        "% BELOW_DOC Help text below header.\n"
        "%   Indented example line.\n"
        "  y = x + 1;\n"
        "end\n"
        "\n"
        "%{\n"
        "  Block comment description.\n"
        "  Second line.\n"
        "%}\n"
        "function y = block_doc(x)\n"
        "  y = top_doc(x);\n"
        "end\n"
        "\n"
        "z = 1; % trailing comment\n"
        "function y = no_doc(x)\n"
        "  y = x;\n"
        "end\n";

    Parser p;
    parser_init(&p, code);
    ASTNode *prog = parser_parse(&p);

    AnalysisResult res;
    visitor_analyze(&res, &p, prog);

    const Symbol *top_fn = visitor_find_definition(&res, 4, 13);
    ASSERT_TRUE(top_fn != NULL && top_fn->doc != NULL, "Expected doc for top_doc");
    ASSERT_TRUE(strcmp(top_fn->doc, "Compute scaled output.\nMulti-line top doc.") == 0,
                "top_doc comment text mismatch");
    ASSERT_TRUE(strstr(top_fn->doc, "Detached file header") == NULL,
                "Detached comment should not be included");

    const Symbol *below_fn = visitor_find_definition(&res, 8, 13);
    ASSERT_TRUE(below_fn != NULL && below_fn->doc != NULL, "Expected doc for below_doc");
    ASSERT_TRUE(strcmp(below_fn->doc, "BELOW_DOC Help text below header.\n  Indented example line.") == 0,
                "below_doc comment text mismatch");

    const Symbol *block_fn = visitor_find_definition(&res, 18, 13);
    ASSERT_TRUE(block_fn != NULL && block_fn->doc != NULL, "Expected doc for block_doc");
    ASSERT_TRUE(strcmp(block_fn->doc, "Block comment description.\nSecond line.") == 0,
                "block_doc comment text mismatch");

    const Symbol *none_fn = visitor_find_definition(&res, 23, 13);
    ASSERT_TRUE(none_fn != NULL && none_fn->doc == NULL,
                "Trailing comment on previous code line must not attach to no_doc");

    CompletionList comp;
    visitor_get_completions(&res, code, 19, 9, &comp);
    bool checked_top_comp = false;
    for (size_t i = 0; i < comp.count; i++) {
        if (strcmp(comp.items[i].label, "top_doc") == 0) {
            checked_top_comp = true;
            ASSERT_TRUE(comp.items[i].documentation != NULL &&
                        strstr(comp.items[i].documentation, "Compute scaled output.") != NULL,
                        "Completion documentation should include function comment");
        }
    }
    ASSERT_TRUE(checked_top_comp, "top_doc should appear in completion");
    visitor_free_completions(&comp);

    visitor_free(&res);
    ast_free(prog);
    parser_free(&p);
}

int main(void) {
    test_symbols_and_goto_definition();
    test_semantic_diagnostics();
    test_find_references();
    test_function_doc_comments();
    printf("PASS: test_visitor\n");
    return 0;
}
