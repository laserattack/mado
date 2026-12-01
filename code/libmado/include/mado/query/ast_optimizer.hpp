#pragma once

#include <mado/query/ast.hpp>

namespace mado::query {

class Ast_Optimizer {
  public:
    /// Takes ownership of the tree and converts every string comparison value
    /// to Unicode lowercase, including comparisons nested under logical nodes.
    /// Invalid UTF-8 bytes pass through unchanged. Preserves nodes, their
    /// addresses, operators, and non-string values. A null root returns null.
    static std::unique_ptr<Ast_Node> optimize(std::unique_ptr<Ast_Node> root);
};

} // namespace mado::query
