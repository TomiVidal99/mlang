#include "parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *str_ndup(const char *s, size_t n) {
  char *copy = malloc(n + 1);
  if (!copy) return NULL;
  memcpy(copy, s, n);
  copy[n] = '\0';
  return copy;
}

static void list_init(ASTNodeList *list) {
  list->items = NULL;
  list->count = 0;
  list->capacity = 0;
}

static void list_push(ASTNodeList *list, ASTNode *node) {
  if (!node) return;
  if (list->count >= list->capacity) {
    size_t new_cap = list->capacity == 0 ? 8 : list->capacity * 2;
    ASTNode **new_items = realloc(list->items, new_cap * sizeof(ASTNode *));
    if (!new_items) return;
    list->items = new_items;
    list->capacity = new_cap;
  }
  list->items[list->count++] = node;
}

static void list_free(ASTNodeList *list) {
  for (size_t i = 0; i < list->count; i++) {
    ast_free(list->items[i]);
  }
  free(list->items);
  list->items = NULL;
  list->count = 0;
  list->capacity = 0;
}

static ASTNode *alloc_node(ASTNodeType type, Token tok) {
  ASTNode *node = calloc(1, sizeof(ASTNode));
  if (!node) return NULL;
  node->type = type;
  node->line = tok.line;
  node->column = tok.column;
  node->end_line = tok.line;
  node->end_column = tok.column + tok.length;
  return node;
}

static void record_comment(Parser *p, Token tok, size_t end_line) {
  bool standalone = true;
  const char *src_base = p->tokenizer.src;
  const char *cursor = tok.start;
  while (cursor > src_base && cursor[-1] != '\n') {
    cursor--;
    if (*cursor != ' ' && *cursor != '\t') {
      standalone = false;
      break;
    }
  }

  if (p->comment_count >= p->comment_capacity) {
    size_t new_cap = p->comment_capacity == 0 ? 16 : p->comment_capacity * 2;
    CommentToken *new_comments = realloc(p->comments, new_cap * sizeof(CommentToken));
    if (!new_comments) return;
    p->comments = new_comments;
    p->comment_capacity = new_cap;
  }

  CommentToken *c = &p->comments[p->comment_count++];
  c->start = tok.start;
  c->length = tok.length;
  c->line = tok.line;
  c->end_line = end_line;
  c->standalone = standalone;
}

static void advance_token(Parser *p) {
  p->previous = p->current;
  while (1) {
    p->current = tokenizer_next(&p->tokenizer);
    if (p->current.type == TOKEN_COMMENT) {
      record_comment(p, p->current, p->tokenizer.line);
      continue;
    }
    if (p->current.type != TOKEN_ELLIPSIS) {
      break;
    }
  }
}

static void record_error(Parser *p, Token tok, const char *msg) {
  if (p->error_count >= p->error_capacity) {
    size_t new_cap = p->error_capacity == 0 ? 8 : p->error_capacity * 2;
    ParseError *new_errs = realloc(p->errors, new_cap * sizeof(ParseError));
    if (!new_errs) return;
    p->errors = new_errs;
    p->error_capacity = new_cap;
  }
  p->errors[p->error_count].message = str_ndup(msg, strlen(msg));
  p->errors[p->error_count].line = tok.line;
  p->errors[p->error_count].column = tok.column;
  p->error_count++;
}

static bool check(const Parser *p, TokenType type) {
  return p->current.type == type;
}

static bool match(Parser *p, TokenType type) {
  if (!check(p, type)) return false;
  advance_token(p);
  return true;
}

static bool consume(Parser *p, TokenType type, const char *err_msg) {
  if (check(p, type)) {
    advance_token(p);
    return true;
  }
  record_error(p, p->current, err_msg);
  return false;
}

static void skip_separators(Parser *p) {
  while (check(p, TOKEN_NEWLINE) || check(p, TOKEN_SEMICOLON) || check(p, TOKEN_COMMA)) {
    advance_token(p);
  }
}

static void synchronize(Parser *p) {
  while (!check(p, TOKEN_EOF)) {
    if (p->previous.type == TOKEN_NEWLINE || p->previous.type == TOKEN_SEMICOLON) {
      return;
    }
    switch (p->current.type) {
      case TOKEN_FUNCTION:
      case TOKEN_IF:
      case TOKEN_FOR:
      case TOKEN_WHILE:
      case TOKEN_RETURN:
      case TOKEN_END:
        return;
      default:
        advance_token(p);
    }
  }
}

static ASTNode *parse_expression(Parser *p, int min_prec);
static ASTNode *parse_postfix_from(Parser *p, ASTNode *expr);
static ASTNode *parse_expression_from(Parser *p, ASTNode *left, int min_prec);
static ASTNode *parse_statement(Parser *p);

static int get_precedence(TokenType type) {
  switch (type) {
    case TOKEN_OR_OR:
      return 1;
    case TOKEN_AND_AND:
      return 2;
    case TOKEN_OR:
      return 3;
    case TOKEN_AND:
      return 4;
    case TOKEN_EQ:
    case TOKEN_NEQ:
    case TOKEN_LT:
    case TOKEN_LTE:
    case TOKEN_GT:
    case TOKEN_GTE:
      return 5;
    case TOKEN_COLON:
      return 6;
    case TOKEN_PLUS:
    case TOKEN_MINUS:
      return 7;
    case TOKEN_STAR:
    case TOKEN_DOT_STAR:
    case TOKEN_SLASH:
    case TOKEN_DOT_SLASH:
    case TOKEN_BACKSLASH:
    case TOKEN_DOT_BACKSLASH:
      return 8;
    case TOKEN_CARET:
    case TOKEN_DOT_CARET:
      return 9;
    default:
      return 0;
  }
}

static bool is_cmd_stop_token(TokenType type) {
  switch (type) {
    case TOKEN_EOF:
    case TOKEN_NEWLINE:
    case TOKEN_SEMICOLON:
    case TOKEN_COMMA:
    case TOKEN_COMMENT:
    case TOKEN_END:
      return true;
    default:
      return false;
  }
}

static bool token_starts_command_arg(const Token *callee, const Token *next) {
  if (!callee || !next) return false;
  if (is_cmd_stop_token(next->type)) return false;

  /* Must appear on the same line as the command name */
  if (next->line != callee->line) return false;

  /* Must have whitespace between command name and first argument */
  size_t callee_end_col = callee->column + callee->length;
  if (next->column <= callee_end_col) return false;

  switch (next->type) {
    case TOKEN_LPAREN:
    case TOKEN_ASSIGN:
    case TOKEN_EQ:
    case TOKEN_NEQ:
    case TOKEN_LT:
    case TOKEN_LTE:
    case TOKEN_GT:
    case TOKEN_GTE:
    case TOKEN_AND:
    case TOKEN_AND_AND:
    case TOKEN_OR:
    case TOKEN_OR_OR:
    case TOKEN_COLON:
    case TOKEN_TRANSPOSE:
    case TOKEN_DOT_STAR:
    case TOKEN_DOT_SLASH:
    case TOKEN_DOT_BACKSLASH:
    case TOKEN_DOT_CARET:
    case TOKEN_CARET:
    case TOKEN_PLUS:
    case TOKEN_STAR:
    case TOKEN_SLASH:
    case TOKEN_BACKSLASH:
    case TOKEN_LBRACKET:
    case TOKEN_RBRACKET:
    case TOKEN_LBRACE:
    case TOKEN_RBRACE:
    case TOKEN_RPAREN:
      return false;
    case TOKEN_MINUS: {
      /* Allow flags like "-v7.3" or "-end", where there is no space after '-' */
      const char *after = next->start + next->length;
      if (*after == ' ' || *after == '\t' || *after == '\r' || *after == '\n' || *after == '\0') {
        return false;
      }
      return true;
    }
    default:
      return true;
  }
}

static ASTNode *parse_command_call(Parser *p, Token callee_tok) {
  ASTNode *callee = alloc_node(AST_IDENTIFIER, callee_tok);
  callee->data.ident.name = str_ndup(callee_tok.start, callee_tok.length);

  ASTNode *call = alloc_node(AST_CALL, callee_tok);
  call->data.call.callee = callee;
  list_init(&call->data.call.args);

  while (!is_cmd_stop_token(p->current.type) && p->current.line == callee_tok.line) {
    Token arg_start = p->current;
    const char *start_ptr = arg_start.start;
    size_t end_col = arg_start.column + arg_start.length;
    advance_token(p);

    /* Merge immediately adjacent tokens into one argument (e.g., data.mat, ./lib, -v7.3) */
    while (!is_cmd_stop_token(p->current.type) &&
           p->current.line == arg_start.line &&
           p->current.column == end_col) {
      end_col = p->current.column + p->current.length;
      advance_token(p);
    }

    size_t raw_len = end_col - arg_start.column;
    char *quoted = malloc(raw_len + 3);
    if (quoted) {
      if (raw_len >= 2 &&
          (start_ptr[0] == '\'' || start_ptr[0] == '"') &&
          start_ptr[raw_len - 1] == start_ptr[0]) {
        memcpy(quoted, start_ptr, raw_len);
        quoted[raw_len] = '\0';
      } else {
        quoted[0] = '\'';
        memcpy(quoted + 1, start_ptr, raw_len);
        quoted[raw_len + 1] = '\'';
        quoted[raw_len + 2] = '\0';
      }

      ASTNode *arg_node = alloc_node(AST_STRING, arg_start);
      arg_node->end_line = arg_start.line;
      arg_node->end_column = end_col;
      arg_node->data.literal.raw = quoted;
      list_push(&call->data.call.args, arg_node);
    }

    call->end_line = arg_start.line;
    call->end_column = end_col;
  }

  return call;
}

static ASTNode *parse_container(Parser *p, ASTNodeType node_type, TokenType close_tok, Token start_tok) {
  ASTNode *node = alloc_node(node_type, start_tok);
  list_init(&node->data.container.rows);

  while (match(p, TOKEN_NEWLINE) || match(p, TOKEN_SEMICOLON)) {}

  while (!check(p, close_tok) && !check(p, TOKEN_EOF)) {
    ASTNode *row = alloc_node(AST_BLOCK, p->current);
    list_init(&row->data.block.stmts);

    while (!check(p, close_tok) && !check(p, TOKEN_SEMICOLON) &&
        !check(p, TOKEN_NEWLINE) && !check(p, TOKEN_EOF)) {
      ASTNode *elem = parse_expression(p, 1);
      if (elem) {
        list_push(&row->data.block.stmts, elem);
      } else {
        advance_token(p);
      }
      match(p, TOKEN_COMMA);
    }

    if (row->data.block.stmts.count > 0) {
      list_push(&node->data.container.rows, row);
    } else {
      ast_free(row);
    }

    while (match(p, TOKEN_SEMICOLON) || match(p, TOKEN_NEWLINE)) {}
  }

  consume(p, close_tok, "Expected closing bracket or brace");
  node->end_line = p->previous.line;
  node->end_column = p->previous.column + p->previous.length;
  return node;
}

static ASTNode *parse_primary(Parser *p) {
  Token tok = p->current;

  if (match(p, TOKEN_NUMBER)) {
    ASTNode *n = alloc_node(AST_NUMBER, tok);
    n->data.literal.raw = str_ndup(tok.start, tok.length);
    return n;
  }

  if (match(p, TOKEN_STRING)) {
    ASTNode *n = alloc_node(AST_STRING, tok);
    n->data.literal.raw = str_ndup(tok.start, tok.length);
    return n;
  }

  if (match(p, TOKEN_IDENTIFIER)) {
    ASTNode *n = alloc_node(AST_IDENTIFIER, tok);
    n->data.ident.name = str_ndup(tok.start, tok.length);
    return n;
  }

  if (match(p, TOKEN_COLON)) {
    ASTNode *n = alloc_node(AST_IDENTIFIER, tok);
    n->data.ident.name = str_ndup(":", 1);
    return n;
  }

  if (match(p, TOKEN_LPAREN)) {
    ASTNode *expr = parse_expression(p, 1);
    consume(p, TOKEN_RPAREN, "Expected ')' after expression");
    return expr;
  }

  if (match(p, TOKEN_LBRACKET)) {
    return parse_container(p, AST_MATRIX, TOKEN_RBRACKET, tok);
  }

  if (match(p, TOKEN_LBRACE)) {
    return parse_container(p, AST_CELL, TOKEN_RBRACE, tok);
  }

  if (match(p, TOKEN_MINUS) || match(p, TOKEN_PLUS) || match(p, TOKEN_NOT)) {
    ASTNode *operand = parse_expression(p, 10);
    ASTNode *u = alloc_node(AST_UNARY, tok);
    u->data.unary.op = tok.type;
    u->data.unary.operand = operand;
    if (operand) {
      u->end_line = operand->end_line;
      u->end_column = operand->end_column;
    }
    return u;
  }

  record_error(p, tok, "Unexpected token in expression");
  return NULL;
}

static ASTNode *parse_postfix_from(Parser *p, ASTNode *expr) {
  if (!expr) return NULL;

  while (1) {
    if (match(p, TOKEN_TRANSPOSE)) {
      ASTNode *post = alloc_node(AST_POSTFIX, p->previous);
      post->line = expr->line;
      post->column = expr->column;
      post->data.postfix.op = TOKEN_TRANSPOSE;
      post->data.postfix.operand = expr;
      expr = post;
    } else if (match(p, TOKEN_LPAREN)) {
      ASTNode *call = alloc_node(AST_CALL, p->previous);
      call->line = expr->line;
      call->column = expr->column;
      call->data.call.callee = expr;
      list_init(&call->data.call.args);

      if (!check(p, TOKEN_RPAREN)) {
        do {
          ASTNode *arg = parse_expression(p, 1);
          if (arg) {
            list_push(&call->data.call.args, arg);
          }
        } while (match(p, TOKEN_COMMA));
      }
      consume(p, TOKEN_RPAREN, "Expected ')' after argument list");
      call->end_line = p->previous.line;
      call->end_column = p->previous.column + p->previous.length;
      expr = call;
    } else if (match(p, TOKEN_DOT)) {
      if (check(p, TOKEN_IDENTIFIER)) {
        Token field_tok = p->current;
        advance_token(p);
        ASTNode *mem = alloc_node(AST_MEMBER, field_tok);
        mem->line = expr->line;
        mem->column = expr->column;
        mem->data.member.object = expr;
        mem->data.member.field = str_ndup(field_tok.start, field_tok.length);
        expr = mem;
      } else {
        record_error(p, p->current, "Expected field name after '.'");
        break;
      }
    } else {
      break;
    }
  }

  return expr;
}

static ASTNode *parse_expression_from(Parser *p, ASTNode *left, int min_prec) {
  left = parse_postfix_from(p, left);
  if (!left) return NULL;

  while (1) {
    int prec = get_precedence(p->current.type);
    if (prec < min_prec) {
      break;
    }

    Token op_tok = p->current;
    advance_token(p);

    int next_min_prec = (op_tok.type == TOKEN_CARET || op_tok.type == TOKEN_DOT_CARET) ? prec : prec + 1;
    ASTNode *right = parse_expression(p, next_min_prec);

    ASTNode *bin = alloc_node(AST_BINARY, op_tok);
    bin->line = left->line;
    bin->column = left->column;
    bin->data.binary.op = op_tok.type;
    bin->data.binary.left = left;
    bin->data.binary.right = right;
    if (right) {
      bin->end_line = right->end_line;
      bin->end_column = right->end_column;
    }
    left = bin;
  }

  return left;
}

static ASTNode *parse_expression(Parser *p, int min_prec) {
  ASTNode *left = parse_primary(p);
  if (!left) return NULL;
  return parse_expression_from(p, left, min_prec);
}

static ASTNode *parse_block_until(Parser *p, const TokenType *terminators, size_t term_count) {
  ASTNode *block = alloc_node(AST_BLOCK, p->current);
  list_init(&block->data.block.stmts);

  while (!check(p, TOKEN_EOF)) {
    skip_separators(p);
    if (check(p, TOKEN_EOF)) break;

    bool is_term = false;
    for (size_t i = 0; i < term_count; i++) {
      if (check(p, terminators[i])) {
        is_term = true;
        break;
      }
    }
    if (is_term) break;

    ASTNode *stmt = parse_statement(p);
    if (stmt) {
      list_push(&block->data.block.stmts, stmt);
    } else {
      synchronize(p);
    }
  }

  block->end_line = p->previous.line;
  block->end_column = p->previous.column + p->previous.length;
  return block;
}

static ASTIdent *parse_ident_list(Parser *p, TokenType close_tok, size_t *out_count) {
  ASTIdent *list = NULL;
  size_t count = 0;
  size_t cap = 0;

  if (!check(p, close_tok)) {
    do {
      if (check(p, TOKEN_IDENTIFIER) || check(p, TOKEN_NOT)) {
        Token tok = p->current;
        advance_token(p);
        if (count >= cap) {
          cap = cap == 0 ? 4 : cap * 2;
          list = realloc(list, cap * sizeof(ASTIdent));
        }
        list[count].name = str_ndup(tok.start, tok.length);
        list[count].line = tok.line;
        list[count].column = tok.column;
        count++;
      } else {
        record_error(p, p->current, "Expected parameter or output identifier");
        break;
      }
    } while (match(p, TOKEN_COMMA));
  }

  *out_count = count;
  return list;
}

static ASTNode *parse_function(Parser *p, Token fn_tok) {
  ASTNode *fn = alloc_node(AST_FUNCTION, fn_tok);

  if (match(p, TOKEN_LBRACKET)) {
    fn->data.func.outputs = parse_ident_list(p, TOKEN_RBRACKET, &fn->data.func.output_count);
    consume(p, TOKEN_RBRACKET, "Expected ']' after output list");
    consume(p, TOKEN_ASSIGN, "Expected '=' after function outputs");
  } else if (check(p, TOKEN_IDENTIFIER)) {
    Token first_id = p->current;
    advance_token(p);
    if (match(p, TOKEN_ASSIGN)) {
      fn->data.func.outputs = malloc(sizeof(ASTIdent));
      fn->data.func.outputs[0].name = str_ndup(first_id.start, first_id.length);
      fn->data.func.outputs[0].line = first_id.line;
      fn->data.func.outputs[0].column = first_id.column;
      fn->data.func.output_count = 1;
    } else {
      fn->data.func.name = str_ndup(first_id.start, first_id.length);
      fn->data.func.name_line = first_id.line;
      fn->data.func.name_col = first_id.column;
    }
  }

  if (!fn->data.func.name) {
    if (check(p, TOKEN_IDENTIFIER)) {
      Token name_tok = p->current;
      advance_token(p);
      fn->data.func.name = str_ndup(name_tok.start, name_tok.length);
      fn->data.func.name_line = name_tok.line;
      fn->data.func.name_col = name_tok.column;
    } else {
      record_error(p, p->current, "Expected function name");
      fn->data.func.name = str_ndup("<anonymous>", 11);
    }
  }

  if (match(p, TOKEN_LPAREN)) {
    fn->data.func.params = parse_ident_list(p, TOKEN_RPAREN, &fn->data.func.param_count);
    consume(p, TOKEN_RPAREN, "Expected ')' after parameter list");
  }
  fn->data.func.header_end_line = p->previous.line;

  TokenType terms[] = {TOKEN_END, TOKEN_FUNCTION};
  fn->data.func.body = parse_block_until(p, terms, 2);

  if (match(p, TOKEN_END)) {
    fn->end_line = p->previous.line;
    fn->end_column = p->previous.column + p->previous.length;
  } else if (fn->data.func.body) {
    fn->end_line = fn->data.func.body->end_line;
    fn->end_column = fn->data.func.body->end_column;
  }

  return fn;
}

static ASTNode *parse_if(Parser *p, Token if_tok) {
  ASTNode *node = alloc_node(AST_IF, if_tok);
  node->data.if_stmt.cond = parse_expression(p, 1);

  TokenType terms[] = {TOKEN_ELSEIF, TOKEN_ELSE, TOKEN_END};
  node->data.if_stmt.then_branch = parse_block_until(p, terms, 3);

  if (check(p, TOKEN_ELSEIF)) {
    Token elseif_tok = p->current;
    advance_token(p);
    node->data.if_stmt.else_branch = parse_if(p, elseif_tok);
    node->end_line = node->data.if_stmt.else_branch->end_line;
    node->end_column = node->data.if_stmt.else_branch->end_column;
    return node;
  }

  if (match(p, TOKEN_ELSE)) {
    TokenType end_term[] = {TOKEN_END};
    node->data.if_stmt.else_branch = parse_block_until(p, end_term, 1);
  }

  consume(p, TOKEN_END, "Expected 'end' to close 'if' block");
  node->end_line = p->previous.line;
  node->end_column = p->previous.column + p->previous.length;
  return node;
}

static ASTNode *parse_for(Parser *p, Token for_tok) {
  ASTNode *node = alloc_node(AST_FOR, for_tok);
  if (check(p, TOKEN_IDENTIFIER)) {
    Token var_tok = p->current;
    advance_token(p);
    node->data.for_stmt.var_name = str_ndup(var_tok.start, var_tok.length);
  } else {
    record_error(p, p->current, "Expected loop variable after 'for'");
  }
  consume(p, TOKEN_ASSIGN, "Expected '=' in 'for' loop");
  node->data.for_stmt.iter = parse_expression(p, 1);

  TokenType terms[] = {TOKEN_END};
  node->data.for_stmt.body = parse_block_until(p, terms, 1);
  consume(p, TOKEN_END, "Expected 'end' to close 'for' loop");
  node->end_line = p->previous.line;
  node->end_column = p->previous.column + p->previous.length;
  return node;
}

static ASTNode *parse_while(Parser *p, Token while_tok) {
  ASTNode *node = alloc_node(AST_WHILE, while_tok);
  node->data.while_stmt.cond = parse_expression(p, 1);

  TokenType terms[] = {TOKEN_END};
  node->data.while_stmt.body = parse_block_until(p, terms, 1);
  consume(p, TOKEN_END, "Expected 'end' to close 'while' loop");
  node->end_line = p->previous.line;
  node->end_column = p->previous.column + p->previous.length;
  return node;
}

static ASTNode *parse_statement(Parser *p) {
  Token tok = p->current;

  if (match(p, TOKEN_FUNCTION)) {
    return parse_function(p, tok);
  }
  if (match(p, TOKEN_IF)) {
    return parse_if(p, tok);
  }
  if (match(p, TOKEN_FOR)) {
    return parse_for(p, tok);
  }
  if (match(p, TOKEN_WHILE)) {
    return parse_while(p, tok);
  }
  if (match(p, TOKEN_RETURN)) {
    return alloc_node(AST_RETURN, tok);
  }
  if (match(p, TOKEN_BREAK)) {
    return alloc_node(AST_BREAK, tok);
  }
  if (match(p, TOKEN_CONTINUE)) {
    return alloc_node(AST_CONTINUE, tok);
  }

  ASTNode *lhs = NULL;
  if (match(p, TOKEN_IDENTIFIER)) {
    if (token_starts_command_arg(&tok, &p->current)) {
      ASTNode *cmd = parse_command_call(p, tok);
      ASTNode *stmt = alloc_node(AST_EXPR_STMT, tok);
      stmt->data.expr_stmt.expr = cmd;
      stmt->end_line = cmd->end_line;
      stmt->end_column = cmd->end_column;
      return stmt;
    }

    ASTNode *ident = alloc_node(AST_IDENTIFIER, tok);
    ident->data.ident.name = str_ndup(tok.start, tok.length);
    lhs = parse_expression_from(p, ident, 1);
  } else {
    lhs = parse_expression(p, 1);
  }

  if (!lhs) {
    return NULL;
  }

  if (match(p, TOKEN_ASSIGN)) {
    ASTNode *rhs = parse_expression(p, 1);
    ASTNode *assign = alloc_node(AST_ASSIGN, tok);
    list_init(&assign->data.assign.targets);
    if (lhs->type == AST_MATRIX && lhs->data.container.rows.count == 1) {
      ASTNode *row = lhs->data.container.rows.items[0];
      for (size_t i = 0; i < row->data.block.stmts.count; i++) {
        list_push(&assign->data.assign.targets, row->data.block.stmts.items[i]);
      }
      row->data.block.stmts.count = 0;
      ast_free(lhs);
    } else {
      list_push(&assign->data.assign.targets, lhs);
    }
    assign->data.assign.value = rhs;
    if (rhs) {
      assign->end_line = rhs->end_line;
      assign->end_column = rhs->end_column;
    }
    return assign;
  }

  ASTNode *stmt = alloc_node(AST_EXPR_STMT, tok);
  stmt->data.expr_stmt.expr = lhs;
  stmt->end_line = lhs->end_line;
  stmt->end_column = lhs->end_column;
  return stmt;
}

void parser_init(Parser *p, const char *src) {
  tokenizer_init(&p->tokenizer, src);
  p->errors = NULL;
  p->error_count = 0;
  p->error_capacity = 0;
  p->comments = NULL;
  p->comment_count = 0;
  p->comment_capacity = 0;
  advance_token(p);
}

ASTNode *parser_parse(Parser *p) {
  ASTNode *prog = alloc_node(AST_PROGRAM, p->current);
  list_init(&prog->data.program.body);

  while (!check(p, TOKEN_EOF)) {
    skip_separators(p);
    if (check(p, TOKEN_EOF)) break;

    ASTNode *stmt = parse_statement(p);
    if (stmt) {
      list_push(&prog->data.program.body, stmt);
    } else {
      synchronize(p);
    }
  }

  prog->end_line = p->previous.line;
  prog->end_column = p->previous.column + p->previous.length;
  return prog;
}

void parser_free(Parser *p) {
  for (size_t i = 0; i < p->error_count; i++) {
    free(p->errors[i].message);
  }
  free(p->errors);
  p->errors = NULL;
  p->error_count = 0;
  p->error_capacity = 0;
  free(p->comments);
  p->comments = NULL;
  p->comment_count = 0;
  p->comment_capacity = 0;
}

static void free_ident_list(ASTIdent *list, size_t count) {
  for (size_t i = 0; i < count; i++) {
    free(list[i].name);
  }
  free(list);
}

void ast_free(ASTNode *node) {
  if (!node) return;

  switch (node->type) {
    case AST_PROGRAM:
      list_free(&node->data.program.body);
      break;
    case AST_FUNCTION:
      free(node->data.func.name);
      free_ident_list(node->data.func.outputs, node->data.func.output_count);
      free_ident_list(node->data.func.params, node->data.func.param_count);
      ast_free(node->data.func.body);
      break;
    case AST_BLOCK:
      list_free(&node->data.block.stmts);
      break;
    case AST_ASSIGN:
      list_free(&node->data.assign.targets);
      ast_free(node->data.assign.value);
      break;
    case AST_EXPR_STMT:
      ast_free(node->data.expr_stmt.expr);
      break;
    case AST_IF:
      ast_free(node->data.if_stmt.cond);
      ast_free(node->data.if_stmt.then_branch);
      ast_free(node->data.if_stmt.else_branch);
      break;
    case AST_FOR:
      free(node->data.for_stmt.var_name);
      ast_free(node->data.for_stmt.iter);
      ast_free(node->data.for_stmt.body);
      break;
    case AST_WHILE:
      ast_free(node->data.while_stmt.cond);
      ast_free(node->data.while_stmt.body);
      break;
    case AST_IDENTIFIER:
      free(node->data.ident.name);
      break;
    case AST_NUMBER:
    case AST_STRING:
      free(node->data.literal.raw);
      break;
    case AST_BINARY:
      ast_free(node->data.binary.left);
      ast_free(node->data.binary.right);
      break;
    case AST_UNARY:
      ast_free(node->data.unary.operand);
      break;
    case AST_POSTFIX:
      ast_free(node->data.postfix.operand);
      break;
    case AST_CALL:
      ast_free(node->data.call.callee);
      list_free(&node->data.call.args);
      break;
    case AST_MEMBER:
      ast_free(node->data.member.object);
      free(node->data.member.field);
      break;
    case AST_MATRIX:
    case AST_CELL:
      list_free(&node->data.container.rows);
      break;
    default:
      break;
  }

  free(node);
}

const char *ast_node_type_name(ASTNodeType type) {
  switch (type) {
    case AST_PROGRAM: return "PROGRAM";
    case AST_FUNCTION: return "FUNCTION";
    case AST_BLOCK: return "BLOCK";
    case AST_ASSIGN: return "ASSIGN";
    case AST_EXPR_STMT: return "EXPR_STMT";
    case AST_IF: return "IF";
    case AST_FOR: return "FOR";
    case AST_WHILE: return "WHILE";
    case AST_RETURN: return "RETURN";
    case AST_BREAK: return "BREAK";
    case AST_CONTINUE: return "CONTINUE";
    case AST_IDENTIFIER: return "IDENTIFIER";
    case AST_NUMBER: return "NUMBER";
    case AST_STRING: return "STRING";
    case AST_BINARY: return "BINARY";
    case AST_UNARY: return "UNARY";
    case AST_POSTFIX: return "POSTFIX";
    case AST_CALL: return "CALL";
    case AST_MEMBER: return "MEMBER";
    case AST_MATRIX: return "MATRIX";
    case AST_CELL: return "CELL";
    default: return "UNKNOWN";
  }
}
