#include "tokenizer.h"
#include <ctype.h>
#include <string.h>

typedef struct {
    const char *word;
    size_t len;
    TokenType type;
} Keyword;

static const Keyword KEYWORDS[] = {
    {"function", 8, TOKEN_FUNCTION},
    {"end", 3, TOKEN_END},
    {"if", 2, TOKEN_IF},
    {"elseif", 6, TOKEN_ELSEIF},
    {"else", 4, TOKEN_ELSE},
    {"for", 3, TOKEN_FOR},
    {"while", 5, TOKEN_WHILE},
    {"switch", 6, TOKEN_SWITCH},
    {"case", 4, TOKEN_CASE},
    {"otherwise", 9, TOKEN_OTHERWISE},
    {"try", 3, TOKEN_TRY},
    {"catch", 5, TOKEN_CATCH},
    {"return", 6, TOKEN_RETURN},
    {"break", 5, TOKEN_BREAK},
    {"continue", 8, TOKEN_CONTINUE},
    {"global", 6, TOKEN_GLOBAL},
    {"persistent", 10, TOKEN_PERSISTENT},
    {"classdef", 8, TOKEN_CLASSDEF},
    {"properties", 10, TOKEN_PROPERTIES},
    {"methods", 7, TOKEN_METHODS},
    {"events", 6, TOKEN_EVENTS},
    {"endfunction", 11, TOKEN_END},
    {"endif", 5, TOKEN_END},
    {"endfor", 6, TOKEN_END},
    {"endwhile", 8, TOKEN_END},
    {"endswitch", 9, TOKEN_END},
    {"endtry", 6, TOKEN_END},
};

void tokenizer_init(Tokenizer *t, const char *src) {
    t->src = src ? src : "";
    t->pos = 0;
    t->line = 0;
    t->column = 0;
    t->prev_can_transpose = false;
}

static char peek(const Tokenizer *t, size_t offset) {
    size_t idx = t->pos + offset;
    for (size_t i = t->pos; i <= idx; i++) {
        if (t->src[i] == '\0') {
            return '\0';
        }
    }
    return t->src[idx];
}

static char advance(Tokenizer *t) {
    char c = t->src[t->pos];
    if (c == '\0') {
        return '\0';
    }
    t->pos++;
    if (c == '\n') {
        t->line++;
        t->column = 0;
    } else {
        t->column++;
    }
    return c;
}

static Token make_token(TokenType type, const char *start, size_t length, size_t line, size_t col) {
    Token tok = {type, start, length, line, col};
    return tok;
}

static TokenType lookup_keyword(const char *start, size_t len) {
    size_t count = sizeof(KEYWORDS) / sizeof(KEYWORDS[0]);
    for (size_t i = 0; i < count; i++) {
        if (KEYWORDS[i].len == len && memcmp(KEYWORDS[i].word, start, len) == 0) {
            return KEYWORDS[i].type;
        }
    }
    return TOKEN_IDENTIFIER;
}

static bool updates_transpose_state(TokenType type) {
    switch (type) {
        case TOKEN_IDENTIFIER:
        case TOKEN_NUMBER:
        case TOKEN_RPAREN:
        case TOKEN_RBRACKET:
        case TOKEN_RBRACE:
        case TOKEN_TRANSPOSE:
        case TOKEN_END:
            return true;
        default:
            return false;
    }
}

static Token scan_string(Tokenizer *t, char quote, const char *start, size_t line, size_t col) {
    while (t->src[t->pos] != '\0' && t->src[t->pos] != '\n') {
        char c = advance(t);
        if (c == quote) {
            if (t->src[t->pos] == quote) {
                advance(t);
            } else {
                break;
            }
        }
    }
    t->prev_can_transpose = false;
    return make_token(TOKEN_STRING, start, (size_t)(&t->src[t->pos] - start), line, col);
}

static Token scan_number(Tokenizer *t, const char *start, size_t line, size_t col) {
    while (isdigit((unsigned char)t->src[t->pos])) {
        advance(t);
    }
    if (t->src[t->pos] == '.' && isdigit((unsigned char)peek(t, 1))) {
        advance(t);
        while (isdigit((unsigned char)t->src[t->pos])) {
            advance(t);
        }
    }
    if (t->src[t->pos] == 'e' || t->src[t->pos] == 'E') {
        advance(t);
        if (t->src[t->pos] == '+' || t->src[t->pos] == '-') {
            advance(t);
        }
        while (isdigit((unsigned char)t->src[t->pos])) {
            advance(t);
        }
    }
    if (t->src[t->pos] == 'i' || t->src[t->pos] == 'j') {
        advance(t);
    }
    t->prev_can_transpose = true;
    return make_token(TOKEN_NUMBER, start, (size_t)(&t->src[t->pos] - start), line, col);
}

static Token scan_identifier(Tokenizer *t, const char *start, size_t line, size_t col) {
    while (isalnum((unsigned char)t->src[t->pos]) || t->src[t->pos] == '_') {
        advance(t);
    }
    size_t len = (size_t)(&t->src[t->pos] - start);
    TokenType type = lookup_keyword(start, len);
    t->prev_can_transpose = updates_transpose_state(type);
    return make_token(type, start, len, line, col);
}

Token tokenizer_next(Tokenizer *t) {
    while (t->src[t->pos] == ' ' || t->src[t->pos] == '\t' || t->src[t->pos] == '\r') {
        advance(t);
    }

    const char *start = &t->src[t->pos];
    size_t line = t->line;
    size_t col = t->column;
    char c = advance(t);

    if (c == '\0') {
        return make_token(TOKEN_EOF, start, 0, line, col);
    }

    if (c == '\n') {
        t->prev_can_transpose = false;
        return make_token(TOKEN_NEWLINE, start, 1, line, col);
    }

    if (c == '%' || c == '#') {
        bool is_block = false;
        if (c == '%' && t->src[t->pos] == '{') {
            size_t lookahead = t->pos + 1;
            while (t->src[lookahead] == ' ' || t->src[lookahead] == '\t') {
                lookahead++;
            }
            if (t->src[lookahead] == '\n' || t->src[lookahead] == '\r' || t->src[lookahead] == '\0') {
                is_block = true;
            }
        }

        if (is_block) {
            advance(t);
            while (t->src[t->pos] != '\0') {
                if (t->src[t->pos] == '%' && t->src[t->pos + 1] == '}') {
                    advance(t);
                    advance(t);
                    break;
                }
                advance(t);
            }
        } else {
            while (t->src[t->pos] != '\0' && t->src[t->pos] != '\n') {
                advance(t);
            }
        }
        return make_token(TOKEN_COMMENT, start, (size_t)(&t->src[t->pos] - start), line, col);
    }

    if (isalpha((unsigned char)c) || c == '_') {
        return scan_identifier(t, start, line, col);
    }

    if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)t->src[t->pos]))) {
        return scan_number(t, start, line, col);
    }

    if (c == '"') {
        return scan_string(t, '"', start, line, col);
    }

    if (c == '\'') {
        if (t->prev_can_transpose) {
            t->prev_can_transpose = true;
            return make_token(TOKEN_TRANSPOSE, start, 1, line, col);
        }
        return scan_string(t, '\'', start, line, col);
    }

    TokenType type = TOKEN_UNKNOWN;

    switch (c) {
        case '(': type = TOKEN_LPAREN; break;
        case ')': type = TOKEN_RPAREN; break;
        case '[': type = TOKEN_LBRACKET; break;
        case ']': type = TOKEN_RBRACKET; break;
        case '{': type = TOKEN_LBRACE; break;
        case '}': type = TOKEN_RBRACE; break;
        case ',': type = TOKEN_COMMA; break;
        case ';': type = TOKEN_SEMICOLON; break;
        case ':': type = TOKEN_COLON; break;
        case '@': type = TOKEN_AT; break;
        case '+': type = TOKEN_PLUS; break;
        case '-': type = TOKEN_MINUS; break;
        case '*': type = TOKEN_STAR; break;
        case '/': type = TOKEN_SLASH; break;
        case '\\': type = TOKEN_BACKSLASH; break;
        case '^': type = TOKEN_CARET; break;
        case '=':
            if (t->src[t->pos] == '=') { advance(t); type = TOKEN_EQ; }
            else { type = TOKEN_ASSIGN; }
            break;
        case '~':
            if (t->src[t->pos] == '=') { advance(t); type = TOKEN_NEQ; }
            else { type = TOKEN_NOT; }
            break;
        case '!':
            if (t->src[t->pos] == '=') { advance(t); type = TOKEN_NEQ; }
            else { type = TOKEN_NOT; }
            break;
        case '<':
            if (t->src[t->pos] == '=') { advance(t); type = TOKEN_LTE; }
            else { type = TOKEN_LT; }
            break;
        case '>':
            if (t->src[t->pos] == '=') { advance(t); type = TOKEN_GTE; }
            else { type = TOKEN_GT; }
            break;
        case '&':
            if (t->src[t->pos] == '&') { advance(t); type = TOKEN_AND_AND; }
            else { type = TOKEN_AND; }
            break;
        case '|':
            if (t->src[t->pos] == '|') { advance(t); type = TOKEN_OR_OR; }
            else { type = TOKEN_OR; }
            break;
        case '.':
            if (t->src[t->pos] == '.' && t->src[t->pos + 1] == '.') {
                advance(t);
                advance(t);
                type = TOKEN_ELLIPSIS;
            } else if (t->src[t->pos] == '\'') {
                advance(t);
                type = TOKEN_TRANSPOSE;
            } else if (t->src[t->pos] == '*') {
                advance(t);
                type = TOKEN_DOT_STAR;
            } else if (t->src[t->pos] == '/') {
                advance(t);
                type = TOKEN_DOT_SLASH;
            } else if (t->src[t->pos] == '\\') {
                advance(t);
                type = TOKEN_DOT_BACKSLASH;
            } else if (t->src[t->pos] == '^') {
                advance(t);
                type = TOKEN_DOT_CARET;
            } else {
                type = TOKEN_DOT;
            }
            break;
    }

    t->prev_can_transpose = updates_transpose_state(type);
    return make_token(type, start, (size_t)(&t->src[t->pos] - start), line, col);
}

const char *token_type_name(TokenType type) {
    switch (type) {
        case TOKEN_EOF: return "EOF";
        case TOKEN_NEWLINE: return "NEWLINE";
        case TOKEN_IDENTIFIER: return "IDENTIFIER";
        case TOKEN_NUMBER: return "NUMBER";
        case TOKEN_STRING: return "STRING";
        case TOKEN_COMMENT: return "COMMENT";
        case TOKEN_FUNCTION: return "FUNCTION";
        case TOKEN_END: return "END";
        case TOKEN_IF: return "IF";
        case TOKEN_ELSEIF: return "ELSEIF";
        case TOKEN_ELSE: return "ELSE";
        case TOKEN_FOR: return "FOR";
        case TOKEN_WHILE: return "WHILE";
        case TOKEN_SWITCH: return "SWITCH";
        case TOKEN_CASE: return "CASE";
        case TOKEN_OTHERWISE: return "OTHERWISE";
        case TOKEN_TRY: return "TRY";
        case TOKEN_CATCH: return "CATCH";
        case TOKEN_RETURN: return "RETURN";
        case TOKEN_BREAK: return "BREAK";
        case TOKEN_CONTINUE: return "CONTINUE";
        case TOKEN_GLOBAL: return "GLOBAL";
        case TOKEN_PERSISTENT: return "PERSISTENT";
        case TOKEN_CLASSDEF: return "CLASSDEF";
        case TOKEN_PROPERTIES: return "PROPERTIES";
        case TOKEN_METHODS: return "METHODS";
        case TOKEN_EVENTS: return "EVENTS";
        case TOKEN_LPAREN: return "LPAREN";
        case TOKEN_RPAREN: return "RPAREN";
        case TOKEN_LBRACKET: return "LBRACKET";
        case TOKEN_RBRACKET: return "RBRACKET";
        case TOKEN_LBRACE: return "LBRACE";
        case TOKEN_RBRACE: return "RBRACE";
        case TOKEN_COMMA: return "COMMA";
        case TOKEN_SEMICOLON: return "SEMICOLON";
        case TOKEN_COLON: return "COLON";
        case TOKEN_DOT: return "DOT";
        case TOKEN_AT: return "AT";
        case TOKEN_TRANSPOSE: return "TRANSPOSE";
        case TOKEN_ELLIPSIS: return "ELLIPSIS";
        case TOKEN_ASSIGN: return "ASSIGN";
        case TOKEN_EQ: return "EQ";
        case TOKEN_NEQ: return "NEQ";
        case TOKEN_LT: return "LT";
        case TOKEN_LTE: return "LTE";
        case TOKEN_GT: return "GT";
        case TOKEN_GTE: return "GTE";
        case TOKEN_PLUS: return "PLUS";
        case TOKEN_MINUS: return "MINUS";
        case TOKEN_STAR: return "STAR";
        case TOKEN_DOT_STAR: return "DOT_STAR";
        case TOKEN_SLASH: return "SLASH";
        case TOKEN_DOT_SLASH: return "DOT_SLASH";
        case TOKEN_BACKSLASH: return "BACKSLASH";
        case TOKEN_DOT_BACKSLASH: return "DOT_BACKSLASH";
        case TOKEN_CARET: return "CARET";
        case TOKEN_DOT_CARET: return "DOT_CARET";
        case TOKEN_AND: return "AND";
        case TOKEN_AND_AND: return "AND_AND";
        case TOKEN_OR: return "OR";
        case TOKEN_OR_OR: return "OR_OR";
        case TOKEN_NOT: return "NOT";
        default: return "UNKNOWN";
    }
}
