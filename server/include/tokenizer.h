#ifndef TOKENIZER_H
#define TOKENIZER_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    TOKEN_EOF = 0,
    TOKEN_NEWLINE,
    TOKEN_IDENTIFIER,
    TOKEN_NUMBER,
    TOKEN_STRING,
    TOKEN_COMMENT,

    TOKEN_FUNCTION,
    TOKEN_END,
    TOKEN_IF,
    TOKEN_ELSEIF,
    TOKEN_ELSE,
    TOKEN_FOR,
    TOKEN_WHILE,
    TOKEN_SWITCH,
    TOKEN_CASE,
    TOKEN_OTHERWISE,
    TOKEN_TRY,
    TOKEN_CATCH,
    TOKEN_RETURN,
    TOKEN_BREAK,
    TOKEN_CONTINUE,
    TOKEN_GLOBAL,
    TOKEN_PERSISTENT,
    TOKEN_CLASSDEF,
    TOKEN_PROPERTIES,
    TOKEN_METHODS,
    TOKEN_EVENTS,

    TOKEN_LPAREN,
    TOKEN_RPAREN,
    TOKEN_LBRACKET,
    TOKEN_RBRACKET,
    TOKEN_LBRACE,
    TOKEN_RBRACE,
    TOKEN_COMMA,
    TOKEN_SEMICOLON,
    TOKEN_COLON,
    TOKEN_DOT,
    TOKEN_AT,
    TOKEN_TRANSPOSE,
    TOKEN_ELLIPSIS,

    TOKEN_ASSIGN,
    TOKEN_EQ,
    TOKEN_NEQ,
    TOKEN_LT,
    TOKEN_LTE,
    TOKEN_GT,
    TOKEN_GTE,
    TOKEN_PLUS,
    TOKEN_MINUS,
    TOKEN_STAR,
    TOKEN_DOT_STAR,
    TOKEN_SLASH,
    TOKEN_DOT_SLASH,
    TOKEN_BACKSLASH,
    TOKEN_DOT_BACKSLASH,
    TOKEN_CARET,
    TOKEN_DOT_CARET,
    TOKEN_AND,
    TOKEN_AND_AND,
    TOKEN_OR,
    TOKEN_OR_OR,
    TOKEN_NOT,

    TOKEN_UNKNOWN
} TokenType;

typedef struct {
    TokenType type;
    const char *start;
    size_t length;
    size_t line;
    size_t column;
} Token;

typedef struct {
    const char *src;
    size_t pos;
    size_t line;
    size_t column;
    bool prev_can_transpose;
} Tokenizer;

void tokenizer_init(Tokenizer *t, const char *src);
Token tokenizer_next(Tokenizer *t);
const char *token_type_name(TokenType type);

#endif
