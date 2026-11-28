#pragma once

#include "ast.hpp"

enum class AnalysisError {
  None = 0,
  UndeclaredVariable = 1,
  DuplicateDeclaration = 2,
};

AnalysisError semantic_analysis(astNode *root);
