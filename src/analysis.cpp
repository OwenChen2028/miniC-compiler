#include "analysis.hpp"
#include "ast.hpp"
#include <string>
#include <unordered_set>
#include <vector>

namespace {

std::vector<std::unordered_set<std::string>> symbol_tables;
AnalysisError error_code = AnalysisError::None;

void analysis_walk_stmt(astStmt *);

void analysis_walk_nodes(astNode *node) {
  if (!node || error_code != AnalysisError::None)
    return;

  switch (node->type) {
  case ast_prog:
    analysis_walk_nodes(node->prog.ext1);
    analysis_walk_nodes(node->prog.ext2);
    analysis_walk_nodes(node->prog.func);
    break;

  case ast_func:
    symbol_tables.emplace_back(std::unordered_set<std::string>());
    if (node->func.param)
      symbol_tables.back().insert(node->func.param->var.name);
    if (node->func.body->stmt.block.stmt_list) {
      for (astNode *n : *node->func.body->stmt.block.stmt_list) {
        analysis_walk_nodes(n);
        if (error_code != AnalysisError::None)
          break;
      }
    }
    symbol_tables.pop_back();
    break;

  case ast_extern:
    break;

  case ast_var: {
    bool found = false;
    for (int i = (int)symbol_tables.size() - 1; i >= 0; i--) {
      if (symbol_tables[i].find(node->var.name) != symbol_tables[i].end()) {
        found = true;
        break;
      }
    }
    if (!found) {
      error_code = AnalysisError::UndeclaredVariable;
      return;
    }
    break;
  }

  case ast_cnst:
    break;

  case ast_rexpr:
    analysis_walk_nodes(node->rexpr.lhs);
    analysis_walk_nodes(node->rexpr.rhs);
    break;

  case ast_bexpr:
    analysis_walk_nodes(node->bexpr.lhs);
    analysis_walk_nodes(node->bexpr.rhs);
    break;

  case ast_uexpr:
    analysis_walk_nodes(node->uexpr.expr);
    break;

  case ast_stmt:
    analysis_walk_stmt(&node->stmt);
    break;
  }
}

void analysis_walk_stmt(astStmt *stmt) {
  if (!stmt || error_code != AnalysisError::None)
    return;

  switch (stmt->type) {
  case ast_call:
    analysis_walk_nodes(stmt->call.param);
    break;

  case ast_ret:
    analysis_walk_nodes(stmt->ret.expr);
    break;

  case ast_block:
    symbol_tables.emplace_back(std::unordered_set<std::string>());
    if (stmt->block.stmt_list) {
      for (astNode *n : *stmt->block.stmt_list) {
        analysis_walk_nodes(n);
        if (error_code != AnalysisError::None)
          break;
      }
    }
    symbol_tables.pop_back();
    break;

  case ast_while:
    analysis_walk_nodes(stmt->whilen.cond);
    analysis_walk_nodes(stmt->whilen.body);
    break;

  case ast_if:
    analysis_walk_nodes(stmt->ifn.cond);
    analysis_walk_nodes(stmt->ifn.if_body);
    analysis_walk_nodes(stmt->ifn.else_body);
    break;

  case ast_asgn:
    analysis_walk_nodes(stmt->asgn.lhs);
    analysis_walk_nodes(stmt->asgn.rhs);
    break;

  case ast_decl:
    if (symbol_tables.back().find(stmt->decl.name) !=
        symbol_tables.back().end()) {
      error_code = AnalysisError::DuplicateDeclaration;
      return;
    }
    symbol_tables.back().insert(stmt->decl.name);
    break;
  }
}

} // namespace

AnalysisError semantic_analysis(astNode *root) {
  symbol_tables.clear();
  error_code = AnalysisError::None;
  analysis_walk_nodes(root);
  return error_code;
}
