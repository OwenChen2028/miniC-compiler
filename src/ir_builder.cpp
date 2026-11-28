#include "ir_builder.hpp"
#include "ast.hpp"
#include <cstdlib>
#include <cstring>
#include <llvm-c/Core.h>
#include <string.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

LLVMModuleRef module;

namespace {

std::vector<std::unordered_map<std::string, std::string>> renamings;
std::unordered_map<std::string, int> var_counter;

std::unordered_set<std::string> var_set;
std::unordered_map<std::string, LLVMValueRef> var_map;

LLVMValueRef func;
LLVMValueRef print_func;
LLVMValueRef read_func;

LLVMBuilderRef builder;

LLVMBasicBlockRef entryBB;
LLVMBasicBlockRef retBB;

LLVMValueRef ret_ref;

void preprocess_walk_stmt(astStmt *);

void preprocess_walk_nodes(astNode *node) {
  if (!node)
    return;

  switch (node->type) {
  case ast_prog:
    preprocess_walk_nodes(node->prog.ext1);
    preprocess_walk_nodes(node->prog.ext2);
    preprocess_walk_nodes(node->prog.func);
    break;

  case ast_func:
    renamings.emplace_back(std::unordered_map<std::string, std::string>());
    if (node->func.param) {
      std::string orig_name = node->func.param->var.name;
      free(node->func.param->var.name);
      node->func.param->var.name = strdup(
          (orig_name + "." + std::to_string(var_counter[orig_name])).c_str());
      renamings.back()[orig_name] = node->func.param->var.name;
      ++var_counter[orig_name];
      var_set.insert(node->func.param->var.name);
    }
    if (node->func.body->stmt.block.stmt_list) {
      for (astNode *n : *node->func.body->stmt.block.stmt_list) {
        preprocess_walk_nodes(n);
      }
    }
    renamings.pop_back();
    break;

  case ast_extern:
    break;

  case ast_var: {
    for (int i = (int)renamings.size() - 1; i >= 0; i--) {
      auto iter = renamings[i].find(node->var.name);
      if (iter != renamings[i].end()) {
        free(node->var.name);
        node->var.name = strdup(iter->second.c_str());
        break;
      }
    }
    break;
  }

  case ast_cnst:
    break;

  case ast_rexpr:
    preprocess_walk_nodes(node->rexpr.lhs);
    preprocess_walk_nodes(node->rexpr.rhs);
    break;

  case ast_bexpr:
    preprocess_walk_nodes(node->bexpr.lhs);
    preprocess_walk_nodes(node->bexpr.rhs);
    break;

  case ast_uexpr:
    preprocess_walk_nodes(node->uexpr.expr);
    break;

  case ast_stmt:
    preprocess_walk_stmt(&node->stmt);
    break;
  }
}

void preprocess_walk_stmt(astStmt *stmt) {
  if (!stmt)
    return;

  switch (stmt->type) {
  case ast_call:
    preprocess_walk_nodes(stmt->call.param);
    break;

  case ast_ret:
    preprocess_walk_nodes(stmt->ret.expr);
    break;

  case ast_block:
    renamings.push_back(std::unordered_map<std::string, std::string>());
    if (stmt->block.stmt_list) {
      for (astNode *n : *stmt->block.stmt_list) {
        preprocess_walk_nodes(n);
      }
    }
    renamings.pop_back();
    break;

  case ast_while:
    preprocess_walk_nodes(stmt->whilen.cond);
    preprocess_walk_nodes(stmt->whilen.body);
    break;

  case ast_if:
    preprocess_walk_nodes(stmt->ifn.cond);
    preprocess_walk_nodes(stmt->ifn.if_body);
    preprocess_walk_nodes(stmt->ifn.else_body);
    break;

  case ast_asgn:
    preprocess_walk_nodes(stmt->asgn.lhs);
    preprocess_walk_nodes(stmt->asgn.rhs);
    break;

  case ast_decl: {
    std::string orig_name = stmt->decl.name;
    free(stmt->decl.name);
    stmt->decl.name = strdup(
        (orig_name + "." + std::to_string(var_counter[orig_name])).c_str());
    renamings.back()[orig_name] = stmt->decl.name;
    ++var_counter[orig_name];
    var_set.insert(stmt->decl.name);
    break;
  }
  }
}

void preprocess(astNode *root) {
  renamings.clear();
  var_counter.clear();
  var_map.clear();
  var_set.clear();
  preprocess_walk_nodes(root);
}

LLVMValueRef genIRExpr(astNode *);

LLVMBasicBlockRef genIRStmt(astStmt *stmt, LLVMBasicBlockRef startBB) {
  if (!stmt)
    return nullptr;

  switch (stmt->type) {
  case ast_asgn: {
    LLVMPositionBuilderAtEnd(builder, startBB);
    LLVMValueRef assign_src = genIRExpr(stmt->asgn.rhs);
    LLVMValueRef assign_dst = var_map[stmt->asgn.lhs->var.name];
    LLVMBuildStore(builder, assign_src, assign_dst);
    return startBB;
  }

  case ast_call: { // must be print call
    LLVMPositionBuilderAtEnd(builder, startBB);
    LLVMValueRef args[] = {genIRExpr(stmt->call.param)};
    LLVMTypeRef params[] = {LLVMInt32Type()};
    LLVMTypeRef type = LLVMFunctionType(LLVMVoidType(), params, 1, 0);
    LLVMBuildCall2(builder, type, print_func, args, 1, "");
    return startBB;
  }

  case ast_while: {
    LLVMPositionBuilderAtEnd(builder, startBB);
    LLVMBasicBlockRef condBB = LLVMAppendBasicBlock(func, "");
    LLVMBuildBr(builder, condBB);

    LLVMPositionBuilderAtEnd(builder, condBB);
    LLVMValueRef condition = genIRExpr(stmt->whilen.cond);

    LLVMBasicBlockRef trueBB = LLVMAppendBasicBlock(func, "");
    LLVMBasicBlockRef falseBB = LLVMAppendBasicBlock(func, "");

    LLVMBuildCondBr(builder, condition, trueBB, falseBB);

    LLVMBasicBlockRef trueExitBB = genIRStmt(&stmt->whilen.body->stmt, trueBB);

    LLVMPositionBuilderAtEnd(builder, trueExitBB);
    LLVMBuildBr(builder, condBB);

    return falseBB;
  }

  case ast_if: {
    LLVMPositionBuilderAtEnd(builder, startBB);
    LLVMValueRef condition = genIRExpr(stmt->ifn.cond);

    LLVMBasicBlockRef trueBB = LLVMAppendBasicBlock(func, "");
    LLVMBasicBlockRef falseBB = LLVMAppendBasicBlock(func, "");

    LLVMBuildCondBr(builder, condition, trueBB, falseBB);

    if (!stmt->ifn.else_body) {
      LLVMBasicBlockRef ifExitBB = genIRStmt(&stmt->ifn.if_body->stmt, trueBB);
      LLVMPositionBuilderAtEnd(builder, ifExitBB);
      LLVMBuildBr(builder, falseBB);
      return falseBB;
    } else {
      LLVMBasicBlockRef ifExitBB = genIRStmt(&stmt->ifn.if_body->stmt, trueBB);
      LLVMBasicBlockRef elseExitBB =
          genIRStmt(&stmt->ifn.else_body->stmt, falseBB);

      LLVMBasicBlockRef endBB = LLVMAppendBasicBlock(func, "");

      LLVMPositionBuilderAtEnd(builder, ifExitBB);
      LLVMBuildBr(builder, endBB);

      LLVMPositionBuilderAtEnd(builder, elseExitBB);
      LLVMBuildBr(builder, endBB);

      return endBB;
    }
  }

  case ast_ret: {
    LLVMPositionBuilderAtEnd(builder, startBB);
    LLVMValueRef ret_val = genIRExpr(stmt->ret.expr);
    LLVMBuildStore(builder, ret_val, ret_ref);
    LLVMBuildBr(builder, retBB);
    return LLVMAppendBasicBlock(func, "");
  }

  case ast_block: {
    LLVMBasicBlockRef prevBB = startBB;
    for (astNode *n : *stmt->block.stmt_list)
      prevBB = genIRStmt(&n->stmt, prevBB);
    return prevBB;
  }

  case ast_decl:
    return startBB;
  }

  return nullptr;
}

LLVMValueRef genIRExpr(astNode *node) {
  if (!node)
    return nullptr;

  switch (node->type) {
  case ast_cnst:
    return LLVMConstInt(LLVMInt32Type(), node->cnst.value, 0);

  case ast_var: {
    LLVMValueRef var_name = var_map[node->var.name];
    return LLVMBuildLoad2(builder, LLVMInt32Type(), var_name, "");
  }

  case ast_uexpr: {
    LLVMValueRef zero = LLVMConstInt(LLVMInt32Type(), 0, 0);
    return LLVMBuildSub(builder, zero, genIRExpr(node->uexpr.expr), "");
  }

  case ast_bexpr: {
    LLVMValueRef lhs = genIRExpr(node->bexpr.lhs);
    LLVMValueRef rhs = genIRExpr(node->bexpr.rhs);

    switch (node->bexpr.op) {
    case add:
      return LLVMBuildAdd(builder, lhs, rhs, "");
    case sub:
      return LLVMBuildSub(builder, lhs, rhs, "");
    case mul:
      return LLVMBuildMul(builder, lhs, rhs, "");
    case uminus:
      return nullptr;
    }

    return nullptr;
  }

  case ast_rexpr: {
    LLVMValueRef lhs = genIRExpr(node->rexpr.lhs);
    LLVMValueRef rhs = genIRExpr(node->rexpr.rhs);

    switch (node->rexpr.op) {
    case lt:
      return LLVMBuildICmp(builder, LLVMIntSLT, lhs, rhs, "");
    case gt:
      return LLVMBuildICmp(builder, LLVMIntSGT, lhs, rhs, "");
    case le:
      return LLVMBuildICmp(builder, LLVMIntSLE, lhs, rhs, "");
    case ge:
      return LLVMBuildICmp(builder, LLVMIntSGE, lhs, rhs, "");
    case eq:
      return LLVMBuildICmp(builder, LLVMIntEQ, lhs, rhs, "");
    case neq:
      return LLVMBuildICmp(builder, LLVMIntNE, lhs, rhs, "");
    }

    return nullptr;
  }

  case ast_stmt: { // must be read call
    LLVMTypeRef type = LLVMFunctionType(LLVMInt32Type(), nullptr, 0, 0);
    return LLVMBuildCall2(builder, type, read_func, nullptr, 0, "");
  }
  default:
    return nullptr;
  }

  return nullptr;
}

std::unordered_set<LLVMBasicBlockRef> visitedBB;

void markReachableBB(LLVMBasicBlockRef basicBlock) {
  if (!basicBlock)
    return;

  if (visitedBB.find(basicBlock) != visitedBB.end())
    return;

  visitedBB.insert(basicBlock);

  LLVMValueRef terminator = LLVMGetBasicBlockTerminator(basicBlock);
  if (!terminator)
    return;

  for (unsigned int i = 0; i < LLVMGetNumSuccessors(terminator); ++i) {
    markReachableBB(LLVMGetSuccessor(terminator, i));
  }
}

void rmUnreachableBB() {
  visitedBB.clear();
  markReachableBB(entryBB);

  for (LLVMBasicBlockRef basicBlock = entryBB; basicBlock;) {

    LLVMBasicBlockRef nextBB = LLVMGetNextBasicBlock(basicBlock);
    if (visitedBB.find(basicBlock) == visitedBB.end())
      LLVMDeleteBasicBlock(basicBlock);
    basicBlock = nextBB;
  }
}

} // namespace

void build_ir(astNode *root) {
  preprocess(root);

  module = LLVMModuleCreateWithName("");
  LLVMSetTarget(module, "i386-pc-linux-gnu");

  LLVMTypeRef print_params[] = {LLVMInt32Type()};
  LLVMTypeRef print_type = LLVMFunctionType(LLVMVoidType(), print_params, 1, 0);
  print_func = LLVMAddFunction(module, "print", print_type);

  LLVMTypeRef read_type = LLVMFunctionType(LLVMInt32Type(), nullptr, 0, 0);
  read_func = LLVMAddFunction(module, "read", read_type);

  astNode *node = root->prog.func;

  LLVMTypeRef func_params[] = {LLVMInt32Type()};
  LLVMTypeRef func_type =
      LLVMFunctionType(LLVMInt32Type(), node->func.param ? func_params : nullptr,
                       node->func.param ? 1 : 0, 0);
  func = LLVMAddFunction(module, node->func.name, func_type);

  builder = LLVMCreateBuilder();

  entryBB = LLVMAppendBasicBlock(func, "entry");
  LLVMPositionBuilderAtEnd(builder, entryBB);

  var_map.clear();
  for (const std::string &var_name : var_set) { // includes func param
    LLVMValueRef alloc_stmt =
        LLVMBuildAlloca(builder, LLVMInt32Type(), var_name.c_str());
    var_map[var_name] = alloc_stmt;
  }

  // cannot collide with a variable name due to renaming
  ret_ref = LLVMBuildAlloca(builder, LLVMInt32Type(), "ret");

  if (node->func.param)
    LLVMBuildStore(builder, LLVMGetParam(func, 0),
                   var_map[node->func.param->var.name]);

  retBB = LLVMAppendBasicBlock(func, "return");
  LLVMPositionBuilderAtEnd(builder, retBB);

  LLVMValueRef r = LLVMBuildLoad2(builder, LLVMInt32Type(), ret_ref, "");
  LLVMBuildRet(builder, r);

  LLVMBasicBlockRef exitBB = genIRStmt(&node->func.body->stmt, entryBB);

  LLVMValueRef terminator = LLVMGetBasicBlockTerminator(exitBB);
  if (!terminator) {
    LLVMPositionBuilderAtEnd(builder, exitBB);
    LLVMBuildStore(builder, LLVMConstInt(LLVMInt32Type(), 0, 0), ret_ref);
    LLVMBuildBr(builder, retBB);
  }

  rmUnreachableBB();

  LLVMDisposeBuilder(builder);
}
