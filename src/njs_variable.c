
/*
 * Copyright (C) Igor Sysoev
 * Copyright (C) Dmitry Volyntsev
 * Copyright (C) NGINX, Inc.
 */


#include <njs_main.h>


static njs_variable_t *njs_variable_scope_insert(njs_parser_t *parser,
    njs_parser_scope_t *scope, njs_rbtree_node_t *node, uintptr_t atom_id,
    njs_variable_type_t type, njs_index_t index);
static njs_variable_t *njs_variable_alloc(njs_vm_t *vm, njs_mp_t *mem_pool,
    uintptr_t atom_id, njs_variable_type_t type);


njs_variable_t *
njs_variable_add(njs_parser_t *parser, njs_parser_scope_t *scope,
    uintptr_t atom_id, njs_variable_type_t type)
{
    njs_str_t            entry;
    njs_variable_t       *var;
    njs_rbtree_node_t    *node;
    njs_parser_scope_t   *s, *root;
    njs_variable_node_t  var_node, *var_node_new;

    var_node.key = atom_id;

    if (type != NJS_VARIABLE_VAR) {
        if (njs_rbtree_find(&scope->var_names, &var_node.node) != NULL) {
            goto failed;
        }

        node = njs_rbtree_find(&scope->variables, &var_node.node);
        if (node != NULL) {
            var = ((njs_variable_node_t *) node)->variable;
            if (!var->self) {
                goto failed;
            }
        }

        return njs_variable_scope_insert(parser, scope, node, atom_id, type,
                                         NJS_INDEX_NONE);
    }

    s = scope;

    for ( ;; ) {
        node = njs_rbtree_find(&s->variables, &var_node.node);
        if (node != NULL) {
            var = ((njs_variable_node_t *) node)->variable;

            if ((var->type == NJS_VARIABLE_LET
                 || var->type == NJS_VARIABLE_CONST)
                && !var->self)
            {
                goto failed;
            }
        }

        if (s->type == NJS_SCOPE_GLOBAL || s->type == NJS_SCOPE_FUNCTION) {
            root = s;
            break;
        }

        s = s->parent;
        if (njs_slow_path(s == NULL)) {
            njs_parser_ref_error(parser, "scope not found");
            return NULL;
        }
    }

    var = njs_variable_scope_insert(parser, root, node, atom_id,
                                    NJS_VARIABLE_VAR, NJS_INDEX_NONE);
    if (njs_slow_path(var == NULL)) {
        return NULL;
    }

    /*
     * Record VarDeclaredNames in enclosing blocks so later lexical or block
     * function declarations in those blocks detect the redeclaration.
     */
    for (s = scope; s != root; s = s->parent) {
        if (njs_rbtree_find(&s->var_names, &var_node.node) == NULL) {
            var_node_new = njs_variable_node_alloc(parser->mem_pool, NULL,
                                                   atom_id);
            if (njs_slow_path(var_node_new == NULL)) {
                njs_memory_error(parser->vm);
                return NULL;
            }

            njs_rbtree_insert(&s->var_names, &var_node_new->node);
        }
    }

    return var;

failed:

    njs_atom_string_get(parser->vm, atom_id, &entry);

    njs_parser_syntax_error(parser, "\"%V\" has already been declared", &entry);
    return NULL;
}


njs_variable_t *
njs_variable_scope_add(njs_parser_t *parser, njs_parser_scope_t *scope,
    uintptr_t atom_id, njs_variable_type_t type, njs_index_t index)
{
    njs_rbtree_node_t    *node;
    njs_variable_node_t  var_node;

    var_node.key = atom_id;

    node = njs_rbtree_find(&scope->variables, &var_node.node);

    return njs_variable_scope_insert(parser, scope, node, atom_id, type, index);
}


static njs_variable_t *
njs_variable_scope_insert(njs_parser_t *parser, njs_parser_scope_t *scope,
    njs_rbtree_node_t *node, uintptr_t atom_id, njs_variable_type_t type,
    njs_index_t index)
{
    njs_mp_t             *mem_pool;
    njs_variable_t       *var;
    njs_parser_scope_t   *root;
    njs_variable_node_t  *var_node_new;

    if (node != NULL) {
        var = ((njs_variable_node_t *) node)->variable;

        if (var->self) {
            var->self = 0;
            var->type = type;

            if (index == NJS_INDEX_NONE) {
                root = njs_function_scope(scope);
                if (njs_slow_path(root == NULL)) {
                    return NULL;
                }

                var->index = njs_scope_index(root->type, root->items,
                                             NJS_LEVEL_LOCAL, type);
                root->items++;
            }
        }

        return var;
    }

    mem_pool = (scope == parser->persistent_scope) ? parser->vm->mem_pool
                                                   : parser->mem_pool;

    var = njs_variable_alloc(parser->vm, mem_pool, atom_id, type);
    if (njs_slow_path(var == NULL)) {
        goto memory_error;
    }

    var->scope = scope;
    var->index = index;

    if (index == NJS_INDEX_NONE) {
        root = njs_function_scope(scope);
        if (njs_slow_path(root == NULL)) {
            return NULL;
        }

        var->index = njs_scope_index(root->type, root->items, NJS_LEVEL_LOCAL,
                                     type);
        root->items++;
    }

    var_node_new = njs_variable_node_alloc(mem_pool, var, atom_id);
    if (njs_slow_path(var_node_new == NULL)) {
        goto memory_error;
    }

    njs_rbtree_insert(&scope->variables, &var_node_new->node);

    return var;

memory_error:

    njs_memory_error(parser->vm);

    return NULL;
}


njs_int_t
njs_label_add(njs_parser_t *parser, uintptr_t atom_id)
{
    njs_parser_label_t  *label;

    label = njs_mp_alloc(parser->mem_pool, sizeof(njs_parser_label_t));
    if (njs_slow_path(label == NULL)) {
        njs_memory_error(parser->vm);
        return NJS_ERROR;
    }

    label->key = atom_id;

    njs_rbtree_insert(&parser->labels, &label->node);

    return NJS_OK;
}


njs_int_t
njs_label_remove(njs_parser_t *parser, uintptr_t atom_id)
{
    njs_rbtree_node_t   *node;
    njs_parser_label_t  label;

    label.key = atom_id;

    node = njs_rbtree_find(&parser->labels, &label.node);
    if (njs_slow_path(node == NULL)) {
        njs_internal_error(parser->vm, "failed to find label while removing");
        return NJS_ERROR;
    }

    njs_rbtree_delete(&parser->labels, (njs_rbtree_part_t *) node);
    njs_mp_free(parser->mem_pool, node);

    return NJS_OK;
}


njs_bool_t
njs_variable_closure_test(njs_parser_scope_t *root, njs_parser_scope_t *scope)
{
    if (root == scope || scope->type == NJS_SCOPE_GLOBAL) {
        return 0;
    }

    do {
        if (root->type == NJS_SCOPE_FUNCTION) {
            return 1;
        }

        root = root->parent;

    } while (root != scope);

    return 0;
}


njs_variable_t *
njs_variable_resolve(njs_vm_t *vm, njs_parser_node_t *node)
{
    njs_rbtree_node_t    *rb_node;
    njs_parser_scope_t   *scope;
    njs_variable_node_t  var_node;

    scope = node->scope;

    var_node.key = node->u.atom_id;

    do {
        rb_node = njs_rbtree_find(&scope->variables, &var_node.node);

        if (rb_node != NULL) {
            return ((njs_variable_node_t *) rb_node)->variable;
        }

        scope = scope->parent;

    } while (scope != NULL);

    return NULL;
}


static njs_index_t
njs_variable_closure(njs_vm_t *vm, njs_mp_t *mem_pool, njs_variable_t *var,
    njs_parser_scope_t *scope)
{
    njs_index_t               index, prev_index, *idx;
    njs_level_type_t          type;
    njs_rbtree_node_t         *rb_node;
    njs_parser_scope_t        **p;
    njs_parser_rbtree_node_t  *parse_node, ref_node;
#define NJS_VAR_MAX_DEPTH     32
    njs_parser_scope_t        *list[NJS_VAR_MAX_DEPTH];

    ref_node.key = var->atom_id;

    p = list;

    do {
        if (njs_slow_path(p == &list[NJS_VAR_MAX_DEPTH - 1])) {
            njs_error(vm, "maximum depth of nested functions is reached");
            return NJS_INDEX_ERROR;
        }

        if (scope->type == NJS_SCOPE_FUNCTION) {
            *p++ = scope;
        }

        scope = scope->parent;

    } while (scope != var->scope && scope->type != NJS_SCOPE_GLOBAL);

    prev_index = var->index;

    while (p != list) {
        p--;

        scope = *p;

        rb_node = njs_rbtree_find(&scope->references, &ref_node.node);

        parse_node = ((njs_parser_rbtree_node_t *) rb_node);

        type = NJS_LEVEL_LOCAL;

        if (parse_node != NULL) {
            type = njs_scope_index_type(parse_node->index);

            if (p != list && parse_node->index != 0) {
                prev_index = parse_node->index;
                continue;
            }
        }

        if (type != NJS_LEVEL_CLOSURE) {
            /* Create new closure for scope. */

            index = njs_scope_index(scope->type, scope->closures->items,
                                    NJS_LEVEL_CLOSURE, var->type);
            if (njs_slow_path(index == NJS_INDEX_ERROR)) {
                return NJS_INDEX_ERROR;
            }

            idx = njs_arr_add(scope->closures);
            if (njs_slow_path(idx == NULL)) {
                return NJS_INDEX_ERROR;
            }

            *idx = prev_index;

            if (parse_node == NULL) {
                /* Create new reference for closure. */

                parse_node = njs_mp_alloc(mem_pool,
                                          sizeof(njs_parser_rbtree_node_t));
                if (njs_slow_path(parse_node == NULL)) {
                    return NJS_INDEX_ERROR;
                }

                parse_node->key = var->atom_id;

                njs_rbtree_insert(&scope->references, &parse_node->node);
            }

            parse_node->index = index;
        }

        prev_index = parse_node->index;
    }

    return prev_index;
}


njs_variable_t *
njs_variable_reference(njs_vm_t *vm, njs_mp_t *mem_pool,
    njs_parser_node_t *node)
{
    njs_bool_t                closure;
    njs_rbtree_node_t         *rb_node;
    njs_parser_scope_t        *scope;
    njs_parser_rbtree_node_t  *parse_node, ref_node;
    njs_variable_reference_t  *ref;

    ref = &node->u.reference;
    scope = node->scope;

    if (ref->variable == NULL) {
        ref->variable = njs_variable_resolve(vm, node);
        if (njs_slow_path(ref->variable == NULL)) {
            node->not_defined = 1;

            return NULL;
        }
    }

    closure = njs_variable_closure_test(node->scope, ref->variable->scope);

    ref_node.key = node->u.atom_id;

    rb_node = njs_rbtree_find(&scope->references, &ref_node.node);
    if (njs_slow_path(rb_node == NULL)) {
        return NULL;
    }

    parse_node = ((njs_parser_rbtree_node_t *) rb_node);

    if (parse_node->index != NJS_INDEX_NONE) {
        node->index = parse_node->index;

        return ref->variable;
    }

    if (!closure) {
        node->index = ref->variable->index;

        return ref->variable;
    }

    ref->variable->closure = closure;

    node->index = njs_variable_closure(vm, mem_pool, ref->variable, scope);
    if (njs_slow_path(node->index == NJS_INDEX_ERROR)) {
        return NULL;
    }

    return ref->variable;
}


njs_bool_t
njs_label_find(njs_parser_t *parser, uintptr_t atom_id)
{
    njs_parser_label_t  label;

    label.key = atom_id;

    return njs_rbtree_find(&parser->labels, &label.node) != NULL;
}


static njs_variable_t *
njs_variable_alloc(njs_vm_t *vm, njs_mp_t *mem_pool, uintptr_t atom_id,
    njs_variable_type_t type)
{
    njs_variable_t  *var;

    var = njs_mp_zalloc(mem_pool, sizeof(njs_variable_t));
    if (njs_slow_path(var == NULL)) {
        njs_memory_error(vm);
        return NULL;
    }

    var->atom_id = atom_id;
    var->type = type;

    return var;
}


njs_int_t
njs_name_copy(njs_vm_t *vm, njs_str_t *dst, const njs_str_t *src)
{
    dst->length = src->length;

    dst->start = njs_mp_alloc(vm->mem_pool, src->length);

    if (njs_fast_path(dst->start != NULL)) {
        (void) memcpy(dst->start, src->start, src->length);

        return NJS_OK;
    }

    njs_memory_error(vm);

    return NJS_ERROR;
}
