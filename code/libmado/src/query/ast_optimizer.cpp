#include <mado/query/ast_optimizer.hpp>

#include <mado/common/text_utils.hpp>

namespace mado::query {

std::unique_ptr<Ast_Node> Ast_Optimizer::optimize(std::unique_ptr<Ast_Node> root) {
    if (!root)
        return nullptr;

    switch (root->type) {
    case Ast_Node_Type::Comparison_Operator: {
        auto *comparison = static_cast<Ast_Comparison_Operator_Node *>(root.get());
        if (comparison->is_string())
            comparison->value = mado::common::utf8_tolower(comparison->as_string());
        break;
    }

    case Ast_Node_Type::Binary_Operator: {
        auto *binary = static_cast<Ast_Binary_Operator_Node *>(root.get());
        binary->left = optimize(std::move(binary->left));
        binary->right = optimize(std::move(binary->right));
        break;
    }

    case Ast_Node_Type::Unary_Operator: {
        auto *unary = static_cast<Ast_Unary_Operator_Node *>(root.get());
        unary->expr = optimize(std::move(unary->expr));
        break;
    }

    default:
        break;
    }

    return root;
}

} // namespace mado::query
