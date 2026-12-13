#include "tokenizer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    TokenType type;
    const char *text;
} ExpectedToken;

static void assert_tokens(const char *code, const ExpectedToken *expected, size_t count) {
    Tokenizer t;
    tokenizer_init(&t, code);

    size_t idx = 0;
    Token tok;
    while ((tok = tokenizer_next(&t)).type != TOKEN_EOF) {
        if (tok.type == TOKEN_NEWLINE) {
            continue;
        }
        if (idx >= count) {
            fprintf(stderr, "FAIL: Extra token '%.*s' (%s) at %zu:%zu\n",
                    (int)tok.length, tok.start, token_type_name(tok.type), tok.line, tok.column);
            exit(1);
        }
        if (tok.type != expected[idx].type) {
            fprintf(stderr, "FAIL [%zu]: Expected %s, got %s ('%.*s') at %zu:%zu\n",
                    idx, token_type_name(expected[idx].type), token_type_name(tok.type),
                    (int)tok.length, tok.start, tok.line, tok.column);
            exit(1);
        }
        size_t exp_len = strlen(expected[idx].text);
        if (tok.length != exp_len || memcmp(tok.start, expected[idx].text, exp_len) != 0) {
            fprintf(stderr, "FAIL [%zu]: Expected text '%s', got '%.*s'\n",
                    idx, expected[idx].text, (int)tok.length, tok.start);
            exit(1);
        }
        idx++;
    }

    if (idx != count) {
        fprintf(stderr, "FAIL: Expected %zu tokens, got %zu\n", count, idx);
        exit(1);
    }
}

static void test_function_and_transpose(void) {
    const char *code =
        "function [y, z] = compute(A, label)\n"
        "  B = A' + [1, 2; 3, 4].^2;\n"
        "  msg = 'hello ''world''';\n"
        "  if B(1) ~= 0\n"
        "    y = msg;\n"
        "  endif\n"
        "end\n";

    const ExpectedToken expected[] = {
        {TOKEN_FUNCTION, "function"},
        {TOKEN_LBRACKET, "["},
        {TOKEN_IDENTIFIER, "y"},
        {TOKEN_COMMA, ","},
        {TOKEN_IDENTIFIER, "z"},
        {TOKEN_RBRACKET, "]"},
        {TOKEN_ASSIGN, "="},
        {TOKEN_IDENTIFIER, "compute"},
        {TOKEN_LPAREN, "("},
        {TOKEN_IDENTIFIER, "A"},
        {TOKEN_COMMA, ","},
        {TOKEN_IDENTIFIER, "label"},
        {TOKEN_RPAREN, ")"},
        {TOKEN_IDENTIFIER, "B"},
        {TOKEN_ASSIGN, "="},
        {TOKEN_IDENTIFIER, "A"},
        {TOKEN_TRANSPOSE, "'"},
        {TOKEN_PLUS, "+"},
        {TOKEN_LBRACKET, "["},
        {TOKEN_NUMBER, "1"},
        {TOKEN_COMMA, ","},
        {TOKEN_NUMBER, "2"},
        {TOKEN_SEMICOLON, ";"},
        {TOKEN_NUMBER, "3"},
        {TOKEN_COMMA, ","},
        {TOKEN_NUMBER, "4"},
        {TOKEN_RBRACKET, "]"},
        {TOKEN_DOT_CARET, ".^"},
        {TOKEN_NUMBER, "2"},
        {TOKEN_SEMICOLON, ";"},
        {TOKEN_IDENTIFIER, "msg"},
        {TOKEN_ASSIGN, "="},
        {TOKEN_STRING, "'hello ''world'''"},
        {TOKEN_SEMICOLON, ";"},
        {TOKEN_IF, "if"},
        {TOKEN_IDENTIFIER, "B"},
        {TOKEN_LPAREN, "("},
        {TOKEN_NUMBER, "1"},
        {TOKEN_RPAREN, ")"},
        {TOKEN_NEQ, "~="},
        {TOKEN_NUMBER, "0"},
        {TOKEN_IDENTIFIER, "y"},
        {TOKEN_ASSIGN, "="},
        {TOKEN_IDENTIFIER, "msg"},
        {TOKEN_SEMICOLON, ";"},
        {TOKEN_END, "endif"},
        {TOKEN_END, "end"},
    };

    assert_tokens(code, expected, sizeof(expected) / sizeof(expected[0]));
}

static void test_positions_and_comments(void) {
    const char *code = "# octave comment\n%{\nblock\ncomment\n%}\na != b && c || d";
    const ExpectedToken expected[] = {
        {TOKEN_COMMENT, "# octave comment"},
        {TOKEN_COMMENT, "%{\nblock\ncomment\n%}"},
        {TOKEN_IDENTIFIER, "a"},
        {TOKEN_NEQ, "!="},
        {TOKEN_IDENTIFIER, "b"},
        {TOKEN_AND_AND, "&&"},
        {TOKEN_IDENTIFIER, "c"},
        {TOKEN_OR_OR, "||"},
        {TOKEN_IDENTIFIER, "d"},
    };
    assert_tokens(code, expected, sizeof(expected) / sizeof(expected[0]));

    Tokenizer t;
    tokenizer_init(&t, "x = 10;\ny = 20;");
    Token tok = tokenizer_next(&t);
    if (tok.line != 0 || tok.column != 0) exit(1);
    while ((tok = tokenizer_next(&t)).type != TOKEN_NEWLINE) {}
    tok = tokenizer_next(&t);
    if (tok.line != 1 || tok.column != 0) exit(1);
}

int main(void) {
    test_function_and_transpose();
    test_positions_and_comments();
    printf("PASS: test_tokenizer\n");
    return 0;
}
