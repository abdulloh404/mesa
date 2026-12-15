/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdio>
#include "util/symbol_table.h"

struct ctn_ast_location {
   int first_line;
   int first_column;
   int last_line;
   int last_column;
   const char *filename;
};

struct ctn_ast_program {
   struct u_symbol_table *symbols;
   bool preserve_inf = false;
   bool preserve_nan = false;

   struct ctn_ast_node_chain *code;

   struct ctn_ast_expression *wg_size_x_expr;
   struct ctn_ast_expression *wg_size_y_expr;
   struct ctn_ast_expression *wg_size_z_expr;
};

struct ctn_ast_node_chain {
   struct ctn_ast_node *ast;
   struct ctn_ast_node_chain *next;
};

enum ctn_basic_typename {
   CTN_BASIC_TYPE_NONE,
   CTN_BASIC_TYPE_VOID,
   CTN_BASIC_TYPE_CHAR,
   CTN_BASIC_TYPE_SHORT,
   CTN_BASIC_TYPE_INT,
   CTN_BASIC_TYPE_LONG,
   CTN_BASIC_TYPE_HALF,
   CTN_BASIC_TYPE_FLOAT,
   CTN_BASIC_TYPE_DOUBLE,
   CTN_BASIC_TYPE_SIGNED,
   CTN_BASIC_TYPE_UNSIGNED,
   CTN_BASIC_TYPE_BOOL,
   CTN_BASIC_TYPE_ANY,
};

struct ctn_ast_basic_type {
   enum ctn_basic_typename name;
   int num_components;
};

enum ctn_ast_node_type {
   CTN_AST_NODE_TYPE_DECLARATOR,
   CTN_AST_NODE_TYPE_DECLARATION,
   CTN_AST_NODE_TYPE_EXPRESSION,
   CTN_AST_NODE_TYPE_TYPE_SPECIFIER,
   CTN_AST_NODE_TYPE_COMPOUND_STATEMENT,
   CTN_AST_NODE_TYPE_FUNCTION_DEFINITION,
   CTN_AST_NODE_TYPE_CASE_STATEMENT,
   CTN_AST_NODE_TYPE_SELECTION_STATEMENT,
   CTN_AST_NODE_TYPE_ITERATION_STATEMENT,
   CTN_AST_NODE_TYPE_JUMP_STATEMENT,
   CTN_AST_NODE_TYPE_PRINTF_STATEMENT,
};

struct ctn_ast_node {
   enum ctn_ast_node_type type;
   struct ctn_ast_location location;
};

struct ctn_ast_printf_statement : ctn_ast_node {
   ctn_ast_printf_statement(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_PRINTF_STATEMENT;
   }

   const char *fmt;
   struct ctn_ast_expression *params;
};

struct ctn_ast_case_statement : ctn_ast_node {
   ctn_ast_case_statement(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_CASE_STATEMENT;
   }

   /* NULL for default: case */
   struct ctn_ast_expression *case_expr;
   struct ctn_ast_node *substatement;
};

enum ctn_ast_selection_control {
   CTN_AST_SELECTION_CONTROL_NONE,
   CTN_AST_SELECTION_CONTROL_FLATTEN,
   CTN_AST_SELECTION_CONTROL_BRANCH,
   CTN_AST_SELECTION_CONTROL_DIVERGENT_ALWAYS_TAKEN,
};

struct ctn_ast_selection_statement : ctn_ast_node {
   ctn_ast_selection_statement(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_SELECTION_STATEMENT;
   }

   /* switch statements only have a then statement */
   bool is_switch = false;
   enum ctn_ast_selection_control control = CTN_AST_SELECTION_CONTROL_NONE;
   struct ctn_ast_expression *condition;
   struct ctn_ast_node *then_statement;
   struct ctn_ast_node *else_statement = NULL;
};

enum ctn_ast_loop_control {
   CTN_AST_LOOP_CONTROL_NONE,
   CTN_AST_LOOP_CONTROL_UNROLL,
   CTN_AST_LOOP_CONTROL_LOOP,
};
struct ctn_ast_iteration_statement : ctn_ast_node {
   ctn_ast_iteration_statement(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_ITERATION_STATEMENT;
   }

   bool condition_after_body = false;
   enum ctn_ast_loop_control control = CTN_AST_LOOP_CONTROL_NONE;
   /* Can be a declaration or an expression */
   struct ctn_ast_node *init = NULL;
   struct ctn_ast_expression *condition_expr;
   struct ctn_ast_expression *iteration_expr = NULL;
   struct ctn_ast_node *body;
};

enum ctn_ast_jump_type {
   CTN_AST_JUMP_TYPE_CONTINUE,
   CTN_AST_JUMP_TYPE_BREAK,
   CTN_AST_JUMP_TYPE_RETURN,
};

struct ctn_ast_jump_statement : ctn_ast_node {
   ctn_ast_jump_statement(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_JUMP_STATEMENT;
   }

   enum ctn_ast_jump_type jump_type;
   struct ctn_ast_expression *return_expr;
};

struct ctn_ast_compound_statement : ctn_ast_node {
   ctn_ast_compound_statement(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_COMPOUND_STATEMENT;
   }

   struct ctn_ast_node_chain *subchain;
};

struct ctn_ast_function_definition : ctn_ast_node {
   ctn_ast_function_definition(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_FUNCTION_DEFINITION;
   }

   struct ctn_ast_declaration *declaration;
   struct ctn_ast_compound_statement *definition;
};

struct ctn_ast_enumerator {
   struct ctn_ast_enumerator *next;
   const char *identifier;
   struct ctn_ast_expression *value_expr;
};

enum ctn_ast_type_specifier_kind {
   CTN_AST_TYPE_SPECIFIER_KIND_BASIC,
   CTN_AST_TYPE_SPECIFIER_KIND_STRUCT,
   CTN_AST_TYPE_SPECIFIER_KIND_ENUM,
   CTN_AST_TYPE_SPECIFIER_KIND_NAME,
   CTN_AST_TYPE_SPECIFIER_KIND_QUALIFIER,
   CTN_AST_TYPE_SPECIFIER_KIND_STORAGE_CLASS,
   CTN_AST_TYPE_SPECIFIER_KIND_ATTRIBUTE,
};

enum ctn_ast_type_qualifier {
   CTN_AST_TYPE_QUALIFIER_CONST,
   CTN_AST_TYPE_QUALIFIER_RESTRICT,
   CTN_AST_TYPE_QUALIFIER_VOLATILE,
   CTN_AST_TYPE_QUALIFIER_INLINE,
};

enum ctn_ast_storage_class {
   /* Treating typedef as a storage class is a bit weird, but
    * it makes the syntax a bit easier to parse.
    */
   CTN_AST_STORAGE_CLASS_TYPEDEF,
   CTN_AST_STORAGE_CLASS_EXTERN,
   CTN_AST_STORAGE_CLASS_STATIC,
   CTN_AST_STORAGE_CLASS_GLOBAL,
   CTN_AST_STORAGE_CLASS_SHARED,
   CTN_AST_STORAGE_CLASS_PUSH_CONST,
   CTN_AST_STORAGE_CLASS_CONSTANT,
   CTN_AST_STORAGE_CLASS_TEMP,
};

struct ctn_ast_struct_specifier {
   const char *identifier;
   /* Can be NULL for references to structs defined elsewhere */
   struct ctn_ast_declaration_chain *members;
   bool is_union;
};

enum ctn_ast_type_attribute {
   CTN_AST_ATTRIBUTE_COMPUTE_ENTRYPOINT,
   CTN_AST_ATTRIBUTE_NIR_INTRINSIC,
   CTN_AST_ATTRIBUTE_NIR_ALU,
};

/* Any kind of building block for the type part of a declaration.
 * Some examples: Storage class directives (e.g. static), basic type keywords (e.g. int),
 * qualifiers (e.g. const), or typedef names.
 */
struct ctn_ast_type_specifier : ctn_ast_node {
   ctn_ast_type_specifier(): ctn_ast_node()
   {
      type = CTN_AST_NODE_TYPE_TYPE_SPECIFIER;
   }

   /* Points to more specifiers for this type */
   struct ctn_ast_type_specifier *next = NULL;
   ;
   enum ctn_ast_type_specifier_kind kind;
   union {
      /* CTN_AST_TYPE_SPECIFIER_KIND_BASIC */
      struct ctn_ast_basic_type basic_type;
      /* CTN_AST_TYPE_SPECIFIER_KIND_QUALIFIER */
      enum ctn_ast_type_qualifier qualifier;
      /* CTN_AST_TYPE_SPECIFIER_KIND_STORAGE_CLASS */
      enum ctn_ast_storage_class storage_class;
      /* CTN_AST_TYPE_SPECIFIER_KIND_STRUCT */
      struct ctn_ast_struct_specifier struct_info;
      /* CTN_AST_TYPE_SPECIFIER_KIND_ENUM */
      struct {
         const char *identifier;
         /* Can be NULL for references to enums defined elsewhere */
         struct ctn_ast_enumerator *enumerators;
      } enum_info;
      struct {
         enum ctn_ast_type_attribute attrib;
         struct ctn_ast_expression *value;
      } attrib_info;
      /* CTN_AST_TYPE_SPECIFIER_KIND_NAME */
      const char *identifier;
   } specifier;
};

enum ctn_ast_declarator_type {
   CTN_AST_DECLARATOR_TYPE_IDENTIFIER,
   CTN_AST_DECLARATOR_TYPE_POINTER,
   CTN_AST_DECLARATOR_TYPE_FUNCTION,
   CTN_AST_DECLARATOR_TYPE_ARRAY,
};

struct ctn_ast_declarator : ctn_ast_node {
   ctn_ast_declarator()
   {
      type = CTN_AST_NODE_TYPE_DECLARATOR;
   }

   struct ctn_ast_declarator *next = NULL;
   enum ctn_ast_declarator_type decl_type;
   union {
      const char *identifier = NULL;
      struct {
         struct ctn_ast_declarator *pointee;
         struct ctn_ast_type_specifier *qualifiers;
      } pointer;
      struct {
         struct ctn_ast_declarator *child;
         struct ctn_ast_declaration_chain *params;
      } function;
      struct {
         struct ctn_ast_declarator *child;
         struct ctn_ast_expression *size_expr;
      } array;
   };
   struct ctn_ast_expression *initializer_expr = NULL;
   struct ctn_ast_expression *bitcount_expr = NULL;
};

static inline const char *
ctn_ast_declared_identifier(struct ctn_ast_declarator *decl)
{
   for (; decl; decl = decl->next) {
      if (decl->decl_type == CTN_AST_DECLARATOR_TYPE_IDENTIFIER)
         return decl->identifier;

      if (!decl->next && decl->decl_type == CTN_AST_DECLARATOR_TYPE_POINTER)
         return ctn_ast_declared_identifier(decl->pointer.pointee);
      if (!decl->next && decl->decl_type == CTN_AST_DECLARATOR_TYPE_FUNCTION)
         return ctn_ast_declared_identifier(decl->function.child);
      if (!decl->next && decl->decl_type == CTN_AST_DECLARATOR_TYPE_ARRAY)
         return ctn_ast_declared_identifier(decl->array.child);
   }
   return NULL;
}

struct ctn_ast_declaration : ctn_ast_node {
   ctn_ast_declaration()
   {
      type = CTN_AST_NODE_TYPE_DECLARATION;
   }

   struct ctn_ast_type_specifier *declaration;
   struct ctn_ast_declarator *declarator;
};

/* Series of declarations, like struct members or function parameters. */
struct ctn_ast_declaration_chain : ctn_ast_declaration {
   struct ctn_ast_declaration_chain *next;
};

enum ctn_ast_expression_type {
   CTN_AST_EXPRESSION_TYPE_PRIMARY,
   CTN_AST_EXPRESSION_TYPE_UNARY_OP,
   CTN_AST_EXPRESSION_TYPE_TERNARY,
   CTN_AST_EXPRESSION_TYPE_BINARY_OP,
   CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER,
   CTN_AST_EXPRESSION_TYPE_FUNCTION_CALL,
};

struct ctn_ast_expression : ctn_ast_node {
   ctn_ast_expression()
   {
      type = CTN_AST_NODE_TYPE_EXPRESSION;
   }
   enum ctn_ast_expression_type expr_type;
   struct ctn_ast_expression *next = NULL;
};

struct ctn_ast_function_call_expression : ctn_ast_expression {
   ctn_ast_function_call_expression(): ctn_ast_expression()
   {
      expr_type = CTN_AST_EXPRESSION_TYPE_FUNCTION_CALL;
   }

   const char *callee;
   struct ctn_ast_expression *params;
};

struct ctn_ast_designated_initializer_expression : ctn_ast_expression {
   ctn_ast_designated_initializer_expression(): ctn_ast_expression()
   {
      expr_type = CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER;
   }

   /* may be NULL */
   const char *target_member_name;
   struct ctn_ast_expression *initializer;
};

struct ctn_ast_ternary_expression : ctn_ast_expression {
   ctn_ast_ternary_expression(): ctn_ast_expression()
   {
      expr_type = CTN_AST_EXPRESSION_TYPE_TERNARY;
   }

   struct ctn_ast_expression *condition;
   struct ctn_ast_expression *if_true;
   struct ctn_ast_expression *if_false;
};

enum ctn_ast_binary_op {
   /* trivial ops */
   CTN_AST_BINARY_OP_MULTIPLY,
   CTN_AST_BINARY_OP_DIVIDE,
   CTN_AST_BINARY_OP_REMAINDER,
   CTN_AST_BINARY_OP_ADD,
   CTN_AST_BINARY_OP_SUBTRACT,
   CTN_AST_BINARY_OP_LSHIFT,
   CTN_AST_BINARY_OP_RSHIFT,
   CTN_AST_BINARY_OP_LESS,
   CTN_AST_BINARY_OP_GREATER,
   CTN_AST_BINARY_OP_LESS_EQUAL,
   CTN_AST_BINARY_OP_GREATER_EQUAL,
   CTN_AST_BINARY_OP_EQUALS,
   CTN_AST_BINARY_OP_NOT_EQUALS,
   CTN_AST_BINARY_OP_BITAND,
   CTN_AST_BINARY_OP_BITXOR,
   CTN_AST_BINARY_OP_BITOR,
   /* ops that require special handling/cf */
   CTN_AST_FIRST_NONTRIVIAL_BINARY_OP,
   CTN_AST_BINARY_OP_LOGICAL_AND = CTN_AST_FIRST_NONTRIVIAL_BINARY_OP,
   CTN_AST_BINARY_OP_LOGICAL_OR,
   CTN_AST_BINARY_OP_ARRAY_ACCESS,
   /* ops that assign their lhs */
   CTN_AST_FIRST_ASSIGNING_BINARY_OP,
   CTN_AST_BINARY_OP_ASSIGN = CTN_AST_FIRST_ASSIGNING_BINARY_OP,
   CTN_AST_BINARY_OP_MULTIPLY_ASSIGN,
   CTN_AST_BINARY_OP_DIVIDE_ASSIGN,
   CTN_AST_BINARY_OP_REMAINDER_ASSIGN,
   CTN_AST_BINARY_OP_ADD_ASSIGN,
   CTN_AST_BINARY_OP_SUBTRACT_ASSIGN,
   CTN_AST_BINARY_OP_LSHIFT_ASSIGN,
   CTN_AST_BINARY_OP_RSHIFT_ASSIGN,
   CTN_AST_BINARY_OP_BITAND_ASSIGN,
   CTN_AST_BINARY_OP_BITXOR_ASSIGN,
   CTN_AST_BINARY_OP_BITOR_ASSIGN,
};

struct ctn_ast_binary_op_expression : ctn_ast_expression {
   ctn_ast_binary_op_expression(): ctn_ast_expression()
   {
      expr_type = CTN_AST_EXPRESSION_TYPE_BINARY_OP;
   }

   enum ctn_ast_binary_op op;
   struct ctn_ast_expression *lhs;
   struct ctn_ast_expression *rhs;
};

enum ctn_ast_unary_op {
   CTN_AST_UNARY_OP_INCREMENT,
   CTN_AST_UNARY_OP_DECREMENT,
   CTN_AST_UNARY_OP_ADDRESS,
   CTN_AST_UNARY_OP_DEREF,
   CTN_AST_UNARY_OP_PLUS,
   CTN_AST_UNARY_OP_MINUS,
   CTN_AST_UNARY_OP_NOT,
   CTN_AST_UNARY_OP_LOGICAL_NOT,
   CTN_AST_UNARY_OP_TYPECAST,
   CTN_AST_UNARY_OP_MEMBER_ACCESS,
   CTN_AST_UNARY_OP_SIZEOF,
};

struct ctn_ast_unary_op_expression : ctn_ast_expression {
   ctn_ast_unary_op_expression(): ctn_ast_expression()
   {
      expr_type = CTN_AST_EXPRESSION_TYPE_UNARY_OP;
   }

   enum ctn_ast_unary_op op;
   struct ctn_ast_expression *target;
   union {
      struct {
         bool postfix;
      } incdec;
      struct {
         struct ctn_ast_declaration *target_type;
      } cast;
      struct {
         struct ctn_ast_declaration *target_type;
      } size_of;
      struct {
         const char *member_identifier;
      } member_access;
   } parameters;
};

enum ctn_ast_primary_expression_type {
   CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_INT,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_UINT,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_LONG,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_ULONG,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_HALF,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_FLOAT,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_DOUBLE,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_IDENTIFIER,
   CTN_AST_PRIMARY_EXPRESSION_TYPE_NESTED_EXPR,
};

struct ctn_ast_primary_expression : ctn_ast_expression {
   ctn_ast_primary_expression(): ctn_ast_expression()
   {
      expr_type = CTN_AST_EXPRESSION_TYPE_PRIMARY;
   }

   enum ctn_ast_primary_expression_type primary_type;
   union {
      char *identifier;
      unsigned long literal_integer;
      double literal_float;
      ctn_ast_expression *nested;
   } primary_expr;
};

int ctn_ast_to_nir(struct ctn_ast_program *ast, struct ctn_nir_program *ir);

void ctn_ast_print(struct ctn_ast_node_chain *list, FILE *out);
void ctn_ast_print_node(struct ctn_ast_node *node, FILE *out);

void ctn_ast_print_error(const struct ctn_ast_location *location, const char *message);
