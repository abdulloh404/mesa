/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <cstdarg>
#include <cstdio>
#include "util/macros.h"
#include "ctn_ast.h"

struct ctn_ast_printer {
   unsigned indent;
   FILE *output;
};

static void
ctn_ast_push_indent(struct ctn_ast_printer *printer)
{
   ++printer->indent;
}

static void
ctn_ast_pop_indent(struct ctn_ast_printer *printer)
{
   --printer->indent;
}

static void PRINTFLIKE(2, 3) ctn_ast_println(struct ctn_ast_printer *printer, const char *format, ...)
{
   va_list args;
   for (unsigned i = 0; i < printer->indent; ++i)
      fprintf(printer->output, "   ");

   va_start(args, format);
   vfprintf(printer->output, format, args);
   va_end(args);

   fprintf(printer->output, "\n");
}

static void ctn_ast_print_expression(struct ctn_ast_printer *printer, struct ctn_ast_expression *expr);
static void ctn_ast_print_primary_expression(struct ctn_ast_printer *printer, struct ctn_ast_primary_expression *expr);
static void ctn_ast_print_unary_op_expression(struct ctn_ast_printer *printer,
                                              struct ctn_ast_unary_op_expression *expr);
static void ctn_ast_print_binary_op_expression(struct ctn_ast_printer *printer,
                                               struct ctn_ast_binary_op_expression *expr);
static void ctn_ast_print_ternary_expression(struct ctn_ast_printer *printer, struct ctn_ast_ternary_expression *expr);

static void ctn_ast_print_specifier(struct ctn_ast_printer *printer, struct ctn_ast_type_specifier *spec);
static void ctn_ast_print_declarator(struct ctn_ast_printer *printer, struct ctn_ast_declarator *decl);
static void ctn_ast_print_declaration(struct ctn_ast_printer *printer, struct ctn_ast_declaration *decl);
static void ctn_ast_print_compound_statement(struct ctn_ast_printer *printer, struct ctn_ast_compound_statement *stmt);
static void ctn_ast_print_function_definition(struct ctn_ast_printer *printer, struct ctn_ast_function_definition *def);

static void ctn_ast_print_node(struct ctn_ast_printer *printer, struct ctn_ast_node *expr);

static const char *
ctn_ast_basic_type_to_string(enum ctn_basic_typename type)
{
   switch (type) {
   case CTN_BASIC_TYPE_VOID:
      return "void";
   case CTN_BASIC_TYPE_CHAR:
      return "char";
   case CTN_BASIC_TYPE_SHORT:
      return "short";
   case CTN_BASIC_TYPE_INT:
      return "int";
   case CTN_BASIC_TYPE_LONG:
      return "long";
   case CTN_BASIC_TYPE_HALF:
      return "half";
   case CTN_BASIC_TYPE_FLOAT:
      return "float";
   case CTN_BASIC_TYPE_DOUBLE:
      return "double";
   case CTN_BASIC_TYPE_SIGNED:
      return "signed";
   case CTN_BASIC_TYPE_UNSIGNED:
      return "unsigned";
   case CTN_BASIC_TYPE_BOOL:
      return "bool";
   case CTN_BASIC_TYPE_ANY:
      return "__any";
   case CTN_BASIC_TYPE_NONE:
      assert(false);
      return "";
   default:
      UNREACHABLE("invalid type");
   }
}

static const char *
ctn_ast_qualifier_to_string(enum ctn_ast_type_qualifier qualifier)
{
   switch (qualifier) {
   case CTN_AST_TYPE_QUALIFIER_CONST:
      return "const";
   case CTN_AST_TYPE_QUALIFIER_RESTRICT:
      return "restrict";
   case CTN_AST_TYPE_QUALIFIER_VOLATILE:
      return "volatile";
   case CTN_AST_TYPE_QUALIFIER_INLINE:
      return "inline";
   default:
      UNREACHABLE("invalid qualifier");
   }
}

static const char *
ctn_ast_storage_class_to_string(enum ctn_ast_storage_class storage_class)
{
   switch (storage_class) {
   case CTN_AST_STORAGE_CLASS_STATIC:
      return "static";
   case CTN_AST_STORAGE_CLASS_EXTERN:
      return "extern";
   case CTN_AST_STORAGE_CLASS_TYPEDEF:
      return "typedef";
   case CTN_AST_STORAGE_CLASS_GLOBAL:
      return "global";
   case CTN_AST_STORAGE_CLASS_SHARED:
      return "shared";
   case CTN_AST_STORAGE_CLASS_PUSH_CONST:
      return "push_const";
   case CTN_AST_STORAGE_CLASS_CONSTANT:
      return "constant";
   case CTN_AST_STORAGE_CLASS_TEMP:
      return "temp";
   default:
      UNREACHABLE("invalid qualifier");
   }
}

static void
ctn_ast_print_primary_expression(struct ctn_ast_printer *printer, struct ctn_ast_primary_expression *expr)
{
   switch (expr->primary_type) {
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_IDENTIFIER:
      ctn_ast_println(printer, "Identifier (%s)", expr->primary_expr.identifier);
      break;
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_INT:
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_UINT:
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_LONG:
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_ULONG:
      ctn_ast_println(printer, "Literal (%lu)", expr->primary_expr.literal_integer);
      break;
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_HALF:
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_FLOAT:
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_DOUBLE:
      ctn_ast_println(printer, "Literal (%f)", expr->primary_expr.literal_float);
      break;
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_NESTED_EXPR:
      ctn_ast_println(printer, "Expr {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_expression(printer, expr->primary_expr.nested);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");
      break;
   }
}

static void
ctn_ast_print_unary_op_expression(struct ctn_ast_printer *printer, struct ctn_ast_unary_op_expression *expr)
{
   switch (expr->op) {
   case CTN_AST_UNARY_OP_DECREMENT:
   case CTN_AST_UNARY_OP_INCREMENT:
      ctn_ast_println(printer, "%s %s {", expr->op == CTN_AST_UNARY_OP_DECREMENT ? "Decrement" : "Increment",
                      expr->parameters.incdec.postfix ? "(postfix)" : "(prefix)");
      break;
   case CTN_AST_UNARY_OP_ADDRESS:
      ctn_ast_println(printer, "Address of {");
      break;
   case CTN_AST_UNARY_OP_DEREF:
      ctn_ast_println(printer, "Deref {");
      break;
   case CTN_AST_UNARY_OP_PLUS:
      ctn_ast_println(printer, "Unary Plus {");
      break;
   case CTN_AST_UNARY_OP_MINUS:
      ctn_ast_println(printer, "Negate {");
      break;
   case CTN_AST_UNARY_OP_NOT:
      ctn_ast_println(printer, "Bit Not {");
      break;
   case CTN_AST_UNARY_OP_LOGICAL_NOT:
      ctn_ast_println(printer, "Logical Not {");
      break;
   case CTN_AST_UNARY_OP_TYPECAST:
      ctn_ast_println(printer, "Typecast with target {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_declaration(printer, expr->parameters.cast.target_type);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "} of {");
      break;
   case CTN_AST_UNARY_OP_MEMBER_ACCESS:
      ctn_ast_println(printer, "Access Member %s of {", expr->parameters.member_access.member_identifier);
      break;
   case CTN_AST_UNARY_OP_SIZEOF:
      ctn_ast_println(printer, "Size of target {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_declaration(printer, expr->parameters.size_of.target_type);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");
      return;
   }
   ctn_ast_push_indent(printer);
   ctn_ast_print_expression(printer, expr->target);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_binary_op_expression(struct ctn_ast_printer *printer, struct ctn_ast_binary_op_expression *expr)
{
   switch (expr->op) {
   case CTN_AST_BINARY_OP_MULTIPLY:
      ctn_ast_println(printer, "Multiply: lhs {");
      break;
   case CTN_AST_BINARY_OP_DIVIDE:
      ctn_ast_println(printer, "Divide: lhs {");
      break;
   case CTN_AST_BINARY_OP_REMAINDER:
      ctn_ast_println(printer, "Remainder: lhs {");
      break;
   case CTN_AST_BINARY_OP_ADD:
      ctn_ast_println(printer, "Assignment: lhs {");
      break;
   case CTN_AST_BINARY_OP_SUBTRACT:
      ctn_ast_println(printer, "Assignment: lhs {");
      break;
   case CTN_AST_BINARY_OP_LSHIFT:
      ctn_ast_println(printer, "Assignment: lhs {");
      break;
   case CTN_AST_BINARY_OP_RSHIFT:
      ctn_ast_println(printer, "Assignment: lhs {");
      break;
   case CTN_AST_BINARY_OP_LESS:
      ctn_ast_println(printer, "Compare Less: lhs {");
      break;
   case CTN_AST_BINARY_OP_GREATER:
      ctn_ast_println(printer, "Compare Greater: lhs {");
      break;
   case CTN_AST_BINARY_OP_LESS_EQUAL:
      ctn_ast_println(printer, "Compare Less or Equal: lhs {");
      break;
   case CTN_AST_BINARY_OP_GREATER_EQUAL:
      ctn_ast_println(printer, "Compare Greater or Equal: lhs {");
      break;
   case CTN_AST_BINARY_OP_EQUALS:
      ctn_ast_println(printer, "Compare Equal: lhs {");
      break;
   case CTN_AST_BINARY_OP_NOT_EQUALS:
      ctn_ast_println(printer, "Compare Not Equals: lhs {");
      break;
   case CTN_AST_BINARY_OP_BITAND:
      ctn_ast_println(printer, "Bit AND: lhs {");
      break;
   case CTN_AST_BINARY_OP_BITXOR:
      ctn_ast_println(printer, "Bit XOR: lhs {");
      break;
   case CTN_AST_BINARY_OP_BITOR:
      ctn_ast_println(printer, "Bit OR: lhs {");
      break;
   case CTN_AST_BINARY_OP_LOGICAL_AND:
      ctn_ast_println(printer, "Logical And: lhs {");
      break;
   case CTN_AST_BINARY_OP_LOGICAL_OR:
      ctn_ast_println(printer, "Logical Or: lhs {");
      break;
   case CTN_AST_BINARY_OP_ASSIGN:
      ctn_ast_println(printer, "Assignment: lhs {");
      break;
   case CTN_AST_BINARY_OP_MULTIPLY_ASSIGN:
      ctn_ast_println(printer, "Multiply-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_DIVIDE_ASSIGN:
      ctn_ast_println(printer, "Divide-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_REMAINDER_ASSIGN:
      ctn_ast_println(printer, "Remainder-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_ADD_ASSIGN:
      ctn_ast_println(printer, "Add-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_SUBTRACT_ASSIGN:
      ctn_ast_println(printer, "Subtract-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_LSHIFT_ASSIGN:
      ctn_ast_println(printer, "Left-Shift-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_RSHIFT_ASSIGN:
      ctn_ast_println(printer, "Right-Shift-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_BITAND_ASSIGN:
      ctn_ast_println(printer, "Bit-AND-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_BITXOR_ASSIGN:
      ctn_ast_println(printer, "Bit-XOR-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_BITOR_ASSIGN:
      ctn_ast_println(printer, "Bit-OR-then-assign: lhs {");
      break;
   case CTN_AST_BINARY_OP_ARRAY_ACCESS:
      ctn_ast_println(printer, "Array access: lhs {");
      break;
   }
   ctn_ast_push_indent(printer);
   ctn_ast_print_expression(printer, expr->lhs);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}, rhs {");
   ctn_ast_push_indent(printer);
   ctn_ast_print_expression(printer, expr->rhs);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_ternary_expression(struct ctn_ast_printer *printer, struct ctn_ast_ternary_expression *expr)
{
   ctn_ast_println(printer, "Ternary: Condition {");
   ctn_ast_push_indent(printer);
   ctn_ast_print_expression(printer, expr->condition);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}, if true: {");
   ctn_ast_push_indent(printer);
   ctn_ast_print_expression(printer, expr->if_true);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}, if false: {");
   ctn_ast_push_indent(printer);
   ctn_ast_print_expression(printer, expr->if_false);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_designated_initializer_expression(struct ctn_ast_printer *printer,
                                                struct ctn_ast_designated_initializer_expression *expr)
{
   for (struct ctn_ast_designated_initializer_expression *init = expr; init;
        init = (struct ctn_ast_designated_initializer_expression *)init->next) {
      ctn_ast_println(printer, "Designated Init%s%s {", init->target_member_name ? " of " : "",
                      init->target_member_name ?: "");
      ctn_ast_push_indent(printer);
      ctn_ast_print_expression(printer, init->initializer);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");
   }
}

static void
ctn_ast_print_function_call_expression(struct ctn_ast_printer *printer, struct ctn_ast_function_call_expression *call)
{
   ctn_ast_println(printer, "Call %s with params {", call->callee);
   ctn_ast_push_indent(printer);
   for (struct ctn_ast_expression *param = call->params; param; param = param->next) {
      ctn_ast_print_expression(printer, param);
   }
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_expression(struct ctn_ast_printer *printer, struct ctn_ast_expression *expr)
{
   switch (expr->expr_type) {
   case CTN_AST_EXPRESSION_TYPE_PRIMARY:
      ctn_ast_print_primary_expression(printer, (struct ctn_ast_primary_expression *)expr);
      break;
   case CTN_AST_EXPRESSION_TYPE_TERNARY:
      ctn_ast_print_ternary_expression(printer, (struct ctn_ast_ternary_expression *)expr);
      break;
   case CTN_AST_EXPRESSION_TYPE_UNARY_OP:
      ctn_ast_print_unary_op_expression(printer, (struct ctn_ast_unary_op_expression *)expr);
      break;
   case CTN_AST_EXPRESSION_TYPE_BINARY_OP:
      ctn_ast_print_binary_op_expression(printer, (struct ctn_ast_binary_op_expression *)expr);
      break;
   case CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER:
      ctn_ast_print_designated_initializer_expression(printer,
                                                      (struct ctn_ast_designated_initializer_expression *)expr);
      break;
   case CTN_AST_EXPRESSION_TYPE_FUNCTION_CALL:
      ctn_ast_print_function_call_expression(printer, (struct ctn_ast_function_call_expression *)expr);
      break;
   }
}

static void
ctn_ast_print_specifier(struct ctn_ast_printer *printer, struct ctn_ast_type_specifier *spec)
{
   for (; spec; spec = spec->next) {
      switch (spec->kind) {
      case CTN_AST_TYPE_SPECIFIER_KIND_BASIC:
         ctn_ast_println(printer, "%s%u", ctn_ast_basic_type_to_string(spec->specifier.basic_type.name),
                         spec->specifier.basic_type.num_components);
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_STRUCT:
         if (spec->specifier.struct_info.members) {
            ctn_ast_println(printer, "Struct %s {", spec->specifier.struct_info.identifier);
            ctn_ast_push_indent(printer);
            for (auto member = spec->specifier.struct_info.members; member; member = member->next) {
               ctn_ast_println(printer, "Member:");
               ctn_ast_print_specifier(printer, member->declaration);
               ctn_ast_print_declarator(printer, member->declarator);
            }
            ctn_ast_pop_indent(printer);
            ctn_ast_println(printer, "}");
         } else {
            ctn_ast_println(printer, "Struct %s (reference)", spec->specifier.struct_info.identifier);
         }
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_ENUM:
         if (spec->specifier.enum_info.enumerators) {
            ctn_ast_println(printer, "Enum %s {", spec->specifier.enum_info.identifier);
            ctn_ast_push_indent(printer);
            for (auto enumerator = spec->specifier.enum_info.enumerators; enumerator; enumerator = enumerator->next) {
               if (enumerator->value_expr) {
                  ctn_ast_println(printer, "Enumerator %s: {", enumerator->identifier);
                  ctn_ast_push_indent(printer);
                  ctn_ast_print_expression(printer, enumerator->value_expr);
                  ctn_ast_pop_indent(printer);
                  ctn_ast_println(printer, "}");
               } else {
                  ctn_ast_println(printer, "Enumerator %s", enumerator->identifier);
               }
            }
            ctn_ast_pop_indent(printer);
            ctn_ast_println(printer, "}");
         } else {
            ctn_ast_println(printer, "Enum %s (reference)", spec->specifier.enum_info.identifier);
         }
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_NAME:
         ctn_ast_println(printer, "Typename %s", spec->specifier.identifier);
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_QUALIFIER:
         ctn_ast_println(printer, "Qualifier %s", ctn_ast_qualifier_to_string(spec->specifier.qualifier));
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_STORAGE_CLASS:
         ctn_ast_println(printer, "Storage Class %s", ctn_ast_storage_class_to_string(spec->specifier.storage_class));
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_ATTRIBUTE:
         ctn_ast_println(printer, "Attribute {");
         ctn_ast_push_indent(printer);
         switch (spec->specifier.attrib_info.attrib) {
         case CTN_AST_ATTRIBUTE_COMPUTE_ENTRYPOINT:
            ctn_ast_println(printer, "Compute Entrypoint");
            break;
         case CTN_AST_ATTRIBUTE_NIR_INTRINSIC:
            ctn_ast_println(printer, "NIR Intrinsic {");
            ctn_ast_push_indent(printer);
            ctn_ast_print_expression(printer, spec->specifier.attrib_info.value);
            ctn_ast_pop_indent(printer);
            ctn_ast_println(printer, "}");
            break;
         case CTN_AST_ATTRIBUTE_NIR_ALU:
            ctn_ast_println(printer, "NIR ALU {");
            ctn_ast_push_indent(printer);
            ctn_ast_print_expression(printer, spec->specifier.attrib_info.value);
            ctn_ast_pop_indent(printer);
            ctn_ast_println(printer, "}");
            break;
         }
         ctn_ast_pop_indent(printer);
         ctn_ast_println(printer, "}");
         break;
      }
   }
}

static void
ctn_ast_print_declarator(struct ctn_ast_printer *printer, struct ctn_ast_declarator *decl)
{
   for (; decl; decl = decl->next) {
      switch (decl->decl_type) {
      case CTN_AST_DECLARATOR_TYPE_IDENTIFIER:
         ctn_ast_println(printer, "Declarator (Identifier %s)", decl->identifier);
         break;
      case CTN_AST_DECLARATOR_TYPE_POINTER:
         if (decl->pointer.pointee && decl->pointer.pointee->decl_type == CTN_AST_DECLARATOR_TYPE_FUNCTION) {
            /* type* func(param) is (type *) (func) (param) and we're looking at the "(type *)" part right now.
             * Printing "Pointer to" here would be misleading. C is such a lovely language.
             */
            ctn_ast_println(printer, "Pointer returned by:");
         } else {
            ctn_ast_println(printer, "Pointer%s", decl->pointer.pointee ? " to: " : "");
         }

         if (decl->pointer.pointee) {
            ctn_ast_push_indent(printer);
            ctn_ast_print_declarator(printer, decl->pointer.pointee);
            ctn_ast_pop_indent(printer);
         }

         if (decl->pointer.qualifiers) {
            ctn_ast_println(printer, "with qualifiers:");
            ctn_ast_print_specifier(printer, decl->pointer.qualifiers);
         }
         break;
      case CTN_AST_DECLARATOR_TYPE_FUNCTION:
         ctn_ast_println(printer, "Function declared with:");
         ctn_ast_push_indent(printer);
         ctn_ast_print_declarator(printer, decl->function.child);
         ctn_ast_pop_indent(printer);
         if (decl->function.params) {
            ctn_ast_println(printer, "with parameters:");
            for (auto param = decl->function.params; param; param = param->next) {
               ctn_ast_println(printer, "Param:");
               ctn_ast_push_indent(printer);
               ctn_ast_print_specifier(printer, param->declaration);
               ctn_ast_print_declarator(printer, param->declarator);
               ctn_ast_pop_indent(printer);
            }
         }
         break;
      case CTN_AST_DECLARATOR_TYPE_ARRAY:
         ctn_ast_println(printer, "%sArray declared with:", !decl->array.size_expr ? "Flex " : "");
         ctn_ast_push_indent(printer);
         ctn_ast_print_declarator(printer, decl->array.child);
         ctn_ast_pop_indent(printer);
         if (decl->array.size_expr) {
            ctn_ast_println(printer, "with size:");
            ctn_ast_push_indent(printer);
            ctn_ast_print_expression(printer, decl->array.size_expr);
            ctn_ast_pop_indent(printer);
         }
         break;
      }
      if (decl->initializer_expr) {
         ctn_ast_println(printer, "Init {");
         ctn_ast_push_indent(printer);
         ctn_ast_print_expression(printer, decl->initializer_expr);
         ctn_ast_pop_indent(printer);
         ctn_ast_println(printer, "}");
      }
      if (decl->bitcount_expr) {
         ctn_ast_println(printer, "Bit Count {");
         ctn_ast_push_indent(printer);
         ctn_ast_print_expression(printer, decl->bitcount_expr);
         ctn_ast_pop_indent(printer);
         ctn_ast_println(printer, "}");
      }
   }
}

static void
ctn_ast_print_declaration(struct ctn_ast_printer *printer, struct ctn_ast_declaration *decl)
{
   ctn_ast_println(printer, "Declaration with Type:");
   ctn_ast_push_indent(printer);
   ctn_ast_print_specifier(printer, decl->declaration);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "and Declarator {");
   ctn_ast_push_indent(printer);
   ctn_ast_print_declarator(printer, decl->declarator);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_compound_statement(struct ctn_ast_printer *printer, struct ctn_ast_compound_statement *stmt)
{
   ctn_ast_println(printer, "Compound {");
   ctn_ast_push_indent(printer);
   for (struct ctn_ast_node_chain *statement = stmt->subchain; statement; statement = statement->next) {
      ctn_ast_print_node(printer, statement->ast);
   }
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_function_definition(struct ctn_ast_printer *printer, struct ctn_ast_function_definition *def)
{
   ctn_ast_println(printer, "Function Definition for declaration {");
   ctn_ast_push_indent(printer);
   ctn_ast_print_declaration(printer, def->declaration);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}:");
   ctn_ast_print_compound_statement(printer, def->definition);
}

static void
ctn_ast_print_case_statement(struct ctn_ast_printer *printer, struct ctn_ast_case_statement *stmt)
{
   ctn_ast_println(printer, "Case {");
   ctn_ast_push_indent(printer);
   if (stmt->case_expr)
      ctn_ast_print_expression(printer, stmt->case_expr);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}: {");
   ctn_ast_push_indent(printer);
   if (stmt->substatement)
      ctn_ast_print_node(printer, stmt->substatement);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_selection_statement(struct ctn_ast_printer *printer, struct ctn_ast_selection_statement *stmt)
{
   ctn_ast_println(printer, "%s on condition {", stmt->is_switch ? "Switch" : "Selection");
   ctn_ast_push_indent(printer);
   ctn_ast_print_expression(printer, stmt->condition);
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}, then: {");
   ctn_ast_push_indent(printer);
   ctn_ast_print_node(printer, stmt->then_statement);
   ctn_ast_pop_indent(printer);
   if (stmt->else_statement) {
      ctn_ast_println(printer, "}, else: {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_node(printer, stmt->else_statement);
      ctn_ast_pop_indent(printer);
   }
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_iteration_statement(struct ctn_ast_printer *printer, struct ctn_ast_iteration_statement *stmt)
{
   ctn_ast_println(printer, "Iteration Statement:");
   if (stmt->init) {
      ctn_ast_println(printer, "Init: {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_node(printer, stmt->init);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");
   }
   if (stmt->condition_after_body) {
      ctn_ast_println(printer, "Body: {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_node(printer, stmt->body);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");

      ctn_ast_println(printer, "Condition: {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_expression(printer, stmt->condition_expr);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");
   } else {
      ctn_ast_println(printer, "Condition: {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_expression(printer, stmt->condition_expr);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");

      ctn_ast_println(printer, "Body: {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_node(printer, stmt->body);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");
   }

   if (stmt->iteration_expr) {
      ctn_ast_println(printer, "Iteration: {");
      ctn_ast_push_indent(printer);
      ctn_ast_print_expression(printer, stmt->iteration_expr);
      ctn_ast_pop_indent(printer);
      ctn_ast_println(printer, "}");
   }
}

static void
ctn_ast_print_jump_statement(struct ctn_ast_printer *printer, struct ctn_ast_jump_statement *stmt)
{
   switch (stmt->jump_type) {
   case CTN_AST_JUMP_TYPE_BREAK:
      ctn_ast_println(printer, "Break");
      break;
   case CTN_AST_JUMP_TYPE_CONTINUE:
      ctn_ast_println(printer, "Continue");
      break;
   case CTN_AST_JUMP_TYPE_RETURN:
      if (stmt->return_expr) {
         ctn_ast_println(printer, "Return {");
         ctn_ast_push_indent(printer);
         ctn_ast_print_expression(printer, stmt->return_expr);
         ctn_ast_pop_indent(printer);
         ctn_ast_println(printer, "}");
      } else {
         ctn_ast_println(printer, "Return");
      }
      break;
   }
}

static void
ctn_ast_print_printf_statement(struct ctn_ast_printer *printer, struct ctn_ast_printf_statement *stmt)
{
   ctn_ast_println(printer, "Printf %s with params {", stmt->fmt);
   ctn_ast_push_indent(printer);
   for (struct ctn_ast_expression *param = stmt->params; param; param = param->next) {
      ctn_ast_print_expression(printer, param);
   }
   ctn_ast_pop_indent(printer);
   ctn_ast_println(printer, "}");
}

static void
ctn_ast_print_node(struct ctn_ast_printer *printer, struct ctn_ast_node *node)
{
   switch (node->type) {
   case CTN_AST_NODE_TYPE_DECLARATION:
      ctn_ast_print_declaration(printer, (struct ctn_ast_declaration *)node);
      break;
   case CTN_AST_NODE_TYPE_TYPE_SPECIFIER:
      ctn_ast_print_specifier(printer, (struct ctn_ast_type_specifier *)node);
      break;
   case CTN_AST_NODE_TYPE_DECLARATOR:
      ctn_ast_print_declarator(printer, (struct ctn_ast_declarator *)node);
      break;
   case CTN_AST_NODE_TYPE_EXPRESSION:
      ctn_ast_print_expression(printer, (struct ctn_ast_expression *)node);
      break;
   case CTN_AST_NODE_TYPE_COMPOUND_STATEMENT:
      ctn_ast_print_compound_statement(printer, (struct ctn_ast_compound_statement *)node);
      break;
   case CTN_AST_NODE_TYPE_FUNCTION_DEFINITION:
      ctn_ast_print_function_definition(printer, (struct ctn_ast_function_definition *)node);
      break;
   case CTN_AST_NODE_TYPE_CASE_STATEMENT:
      ctn_ast_print_case_statement(printer, (struct ctn_ast_case_statement *)node);
      break;
   case CTN_AST_NODE_TYPE_SELECTION_STATEMENT:
      ctn_ast_print_selection_statement(printer, (struct ctn_ast_selection_statement *)node);
      break;
   case CTN_AST_NODE_TYPE_ITERATION_STATEMENT:
      ctn_ast_print_iteration_statement(printer, (struct ctn_ast_iteration_statement *)node);
      break;
   case CTN_AST_NODE_TYPE_JUMP_STATEMENT:
      ctn_ast_print_jump_statement(printer, (struct ctn_ast_jump_statement *)node);
      break;
   case CTN_AST_NODE_TYPE_PRINTF_STATEMENT:
      ctn_ast_print_printf_statement(printer, (struct ctn_ast_printf_statement *)node);
      break;
   }
}

void
ctn_ast_print(struct ctn_ast_node_chain *list, FILE *out)
{
   ctn_ast_printer printer{
      .output = out,
   };
   for (struct ctn_ast_node_chain *statement = list; statement; statement = statement->next) {
      ctn_ast_print_node(&printer, statement->ast);
   }
}

void
ctn_ast_print_node(struct ctn_ast_node *node, FILE *out)
{
   ctn_ast_printer printer{
      .output = out,
   };
   ctn_ast_print_node(&printer, node);
}

void
ctn_ast_print_error(const struct ctn_ast_location *location, const char *message)
{
   fprintf(stderr, "ctn: error: %s at ", message);
   if (location->filename)
      fprintf(stderr, "\"%s\", ", location->filename);
   if (location->first_line == location->last_line)
      fprintf(stderr, "line %u, ", location->first_line);
   else
      fprintf(stderr, "lines %u-%u, ", location->first_line, location->last_line);
   if (location->first_column == location->last_column)
      fprintf(stderr, "column %u\n", location->first_column);
   else
      fprintf(stderr, "columns %u-%u\n", location->first_column, location->last_column);
}
