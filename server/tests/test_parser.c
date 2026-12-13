#include "parser.h"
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

static void test_function_and_expressions(void) {
  const char *code =
    "function [y, z] = compute(A, scale)\n"
    "  B = A' * scale + [1, 2; 3, 4];\n"
    "  [u, s, v] = svd(B);\n"
    "  if s(1, 1) > 0\n"
    "    y = u(:, 1);\n"
    "  elseif s(1, 1) == 0\n"
    "    y = 0;\n"
    "  else\n"
    "    y = -1;\n"
    "  endif\n"
    "  for k = 1:10\n"
    "    z = v.field + k;\n"
    "  end\n"
    "end\n";

  Parser p;
  parser_init(&p, code);
  ASTNode *prog = parser_parse(&p);

  ASSERT_TRUE(prog != NULL, "Program AST should not be NULL");
  ASSERT_TRUE(p.error_count == 0, "Expected 0 parse errors on valid function");
  ASSERT_TRUE(prog->type == AST_PROGRAM, "Root must be AST_PROGRAM");
  ASSERT_TRUE(prog->data.program.body.count == 1, "Expected 1 top-level function");

  ASTNode *fn = prog->data.program.body.items[0];
  ASSERT_TRUE(fn->type == AST_FUNCTION, "Expected AST_FUNCTION");
  ASSERT_TRUE(strcmp(fn->data.func.name, "compute") == 0, "Function name should be 'compute'");
  ASSERT_TRUE(fn->data.func.output_count == 2, "Expected 2 outputs");
  ASSERT_TRUE(strcmp(fn->data.func.outputs[0].name, "y") == 0, "Output 0 should be 'y'");
  ASSERT_TRUE(strcmp(fn->data.func.outputs[1].name, "z") == 0, "Output 1 should be 'z'");
  ASSERT_TRUE(fn->data.func.param_count == 2, "Expected 2 params");
  ASSERT_TRUE(strcmp(fn->data.func.params[0].name, "A") == 0, "Param 0 should be 'A'");
  ASSERT_TRUE(strcmp(fn->data.func.params[1].name, "scale") == 0, "Param 1 should be 'scale'");

  ASTNode *body = fn->data.func.body;
  ASSERT_TRUE(body && body->data.block.stmts.count == 4, "Expected 4 statements inside function body");

  ASTNode *stmt0 = body->data.block.stmts.items[0];
  ASSERT_TRUE(stmt0->type == AST_ASSIGN, "Stmt 0 should be AST_ASSIGN");
  ASSERT_TRUE(stmt0->data.assign.value->type == AST_BINARY, "RHS should be AST_BINARY");
  ASSERT_TRUE(stmt0->data.assign.value->data.binary.op == TOKEN_PLUS, "Top-level binary op should be '+'");

  ASTNode *stmt1 = body->data.block.stmts.items[1];
  ASSERT_TRUE(stmt1->type == AST_ASSIGN, "Stmt 1 should be multi-output AST_ASSIGN");
  ASSERT_TRUE(stmt1->data.assign.targets.count == 3, "Expected 3 assignment targets [u, s, v]");
  ASSERT_TRUE(stmt1->data.assign.value->type == AST_CALL, "RHS of [u, s, v] should be AST_CALL");

  ASTNode *stmt2 = body->data.block.stmts.items[2];
  ASSERT_TRUE(stmt2->type == AST_IF, "Stmt 2 should be AST_IF");
  ASSERT_TRUE(stmt2->data.if_stmt.else_branch != NULL, "Expected elseif branch");
  ASSERT_TRUE(stmt2->data.if_stmt.else_branch->type == AST_IF, "elseif should chain as nested AST_IF");

  ASTNode *stmt3 = body->data.block.stmts.items[3];
  ASSERT_TRUE(stmt3->type == AST_FOR, "Stmt 3 should be AST_FOR");
  ASSERT_TRUE(strcmp(stmt3->data.for_stmt.var_name, "k") == 0, "For loop variable should be 'k'");

  ast_free(prog);
  parser_free(&p);
}

static void test_syntax_error_recovery(void) {
  const char *bad_code =
    "function broken(x)\n"
    "  y = (1 + 2;\n"
    "  z = 42;\n"
    "end\n";

  Parser p;
  parser_init(&p, bad_code);
  ASTNode *prog = parser_parse(&p);

  ASSERT_TRUE(p.error_count >= 1, "Expected at least 1 parse error for missing ')'");
  ASSERT_TRUE(prog->data.program.body.count == 1, "Function node should still recover");

  ASTNode *fn = prog->data.program.body.items[0];
  ASSERT_TRUE(fn->data.func.body->data.block.stmts.count >= 1, "Should recover subsequent statements");

  ast_free(prog);
  parser_free(&p);
}

int main(void) {
  test_function_and_expressions();
  test_syntax_error_recovery();
  printf("PASS: test_parser\n");
  return 0;
}
