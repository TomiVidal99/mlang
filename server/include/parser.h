#ifndef PARSER_H
#define PARSER_H

#include "tokenizer.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
  AST_PROGRAM = 0,
  AST_FUNCTION,
  AST_BLOCK,
  AST_ASSIGN,
  AST_EXPR_STMT,
  AST_IF,
  AST_FOR,
  AST_WHILE,
  AST_RETURN,
  AST_BREAK,
  AST_CONTINUE,

  AST_IDENTIFIER,
  AST_NUMBER,
  AST_STRING,
  AST_BINARY,
  AST_UNARY,
  AST_POSTFIX,
  AST_CALL,
  AST_MEMBER,
  AST_MATRIX,
  AST_CELL
} ASTNodeType;

typedef struct ASTNode ASTNode;

typedef struct {
  ASTNode **items;
  size_t count;
  size_t capacity;
} ASTNodeList;

typedef struct {
  char *name;
  size_t line;
  size_t column;
} ASTIdent;

struct ASTNode {
  ASTNodeType type;
  size_t line;
  size_t column;
  size_t end_line;
  size_t end_column;

  union {
    struct {
      ASTNodeList body;
    } program;

    struct {
      char *name;
      size_t name_line;
      size_t name_col;
      size_t header_end_line;
      ASTIdent *outputs;
      size_t output_count;
      ASTIdent *params;
      size_t param_count;
      ASTNode *body;
    } func;

    struct {
      ASTNodeList stmts;
    } block;

    struct {
      ASTNodeList targets;
      ASTNode *value;
    } assign;

    struct {
      ASTNode *expr;
    } expr_stmt;

    struct {
      ASTNode *cond;
      ASTNode *then_branch;
      ASTNode *else_branch;
    } if_stmt;

    struct {
      char *var_name;
      ASTNode *iter;
      ASTNode *body;
    } for_stmt;

    struct {
      ASTNode *cond;
      ASTNode *body;
    } while_stmt;

    struct {
      char *name;
    } ident;

    struct {
      char *raw;
    } literal;

    struct {
      TokenType op;
      ASTNode *left;
      ASTNode *right;
    } binary;

    struct {
      TokenType op;
      ASTNode *operand;
    } unary;

    struct {
      TokenType op;
      ASTNode *operand;
    } postfix;

    struct {
      ASTNode *callee;
      ASTNodeList args;
    } call;

    struct {
      ASTNode *object;
      char *field;
    } member;

    struct {
      ASTNodeList rows;
    } container;
  } data;
};

typedef struct {
  char *message;
  size_t line;
  size_t column;
} ParseError;

typedef struct {
  const char *start;
  size_t length;
  size_t line;
  size_t end_line;
  bool standalone;
} CommentToken;

typedef struct {
  Tokenizer tokenizer;
  Token current;
  Token previous;
  ParseError *errors;
  size_t error_count;
  size_t error_capacity;
  CommentToken *comments;
  size_t comment_count;
  size_t comment_capacity;
} Parser;

void parser_init(Parser *p, const char *src);
ASTNode *parser_parse(Parser *p);
void parser_free(Parser *p);
void ast_free(ASTNode *node);
const char *ast_node_type_name(ASTNodeType type);

#endif
