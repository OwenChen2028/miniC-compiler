#include "analysis.hpp"
#include "ast.hpp"
#include "backend.hpp"
#include "ir_builder.hpp"
#include "optimizer.hpp"
#include "parser.hpp"
#include <cstdio>
#include <llvm-c/Core.h>
#include <llvm-c/IRReader.h>
#include <llvm-c/Support.h>

extern astNode *root;
extern LLVMModuleRef module;
extern FILE *out_fp;

extern FILE *yyin;
extern void yylex_destroy();

int main(int argc, char *argv[]) {
  FILE *input_fp = nullptr;
  if (argc >= 2) {
    yyin = fopen(argv[1], "r");

    if (yyin == nullptr) {
      fprintf(stderr, "Error: failed to open input.\n");
      return 1;
    }
    input_fp = yyin;
  }

  int result = yyparse();
  if (result == 0) {
    if (!root) {
      fprintf(stderr, "Error: AST root is NULL.\n");
      result = 1;
    } else {
      const AnalysisError analysis_error = semantic_analysis(root);
      result = static_cast<int>(analysis_error);
      switch (analysis_error) {
      case AnalysisError::None:
        // printNode(root);
        build_ir(root);
        if (!module) {
          fprintf(stderr, "Error: LLVM Module is NULL.\n");
          result = 1;
          break;
        }
        // LLVMDumpModule(module);
        optimize_ir(module);
        // LLVMDumpModule(module);
        if (argc >= 3) {
          out_fp = fopen(argv[2], "w");
          if (out_fp == nullptr) {
            fprintf(stderr, "Error: failed to open output.\n");
            result = 1;
            break;
          }
        } else {
          out_fp = stdout;
        }
        generate_code(module);
        break;
      case AnalysisError::UndeclaredVariable:
        printf("Variable used before declaration.\n");
        break;
      case AnalysisError::DuplicateDeclaration:
        printf("Variable declared twice in one scope.\n");
        break;
      }
    }
  }

  yylex_destroy();
  if (root) {
    freeNode(root);
    root = nullptr;
  }
  if (module)
    LLVMDisposeModule(module);
  if (out_fp && out_fp != stdout)
    fclose(out_fp);
  if (input_fp)
    fclose(input_fp);
  LLVMShutdown();

  return result != 0;
}
