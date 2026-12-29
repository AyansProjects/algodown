/* Algodown core -> GDScript (Godot 4.3+), run headless: `godot --headless --no-header --script main.gd`. A port of the
 * reference compiler's languages/gdscript/backend.py.
 *
 * `int` is a 64-bit int, `float` a double, strings Strings (indexed by code point), lists Arrays, dicts
 * Dictionaries (insertion ordered), sets Dictionaries of `item: true`, tuples Arrays ending in `Mdc.TUPLE` (so
 * they compare and hash by value), `None` null. Classes, enums and `Program` (the free functions, constants and
 * `main`) are inner classes of `main.gd`, which extends SceneTree.
 *
 * GDScript has no exceptions. `raise` sets `Mdc.err` and returns; after each call that can raise (the checker
 * marks them: `fails`) the caller checks `Mdc.failed()` and returns too, and a `try` is a loop run once that the
 * error leaves with `break`, followed by the handler. The checker forbids return/break/continue inside `try`, so
 * that `break` is always ours. */
#include "../../core/dynamic.h"

#include <math.h>
#include <stdio.h>

#include "godot_names.h"
#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const NAMES[][2] = {
    {"__add__", "opAdd"}, {"__sub__", "opSub"}, {"__mul__", "opMul"}, {"__truediv__", "opDiv"}, {"__lt__", "opLt"},
    {"__le__", "opLe"}, {"__gt__", "opGt"}, {"__ge__", "opGe"}, {"__eq__", "mdcEq"}, {"__str__", "_to_string"}};

static const char *const RESERVED[] = {
    "if", "elif", "else", "for", "while", "match", "when", "break", "continue", "pass", "return", "class",
    "class_name", "extends", "is", "in", "as", "self", "super", "signal", "func", "static", "const", "enum", "var",
    "breakpoint", "preload", "await", "yield", "assert", "void", "PI", "TAU", "INF", "NAN", "not", "and", "or",
    "true", "false", "null", "trait", "namespace", "print", "printerr", "str", "len", "range", "float", "int",
    "bool", "absi", "absf", "mini", "maxi", "minf", "maxf", "sqrt", "pow", "floor", "ceil", "floorf", "ceilf",
    "fmod", "atan2", "typeof", "is_nan", "is_inf", "Mdc", "Program", "quit", NULL};

/* methods and properties of Object / RefCounted that a class must not redefine by accident */
static const char *const MEMBER_RESERVED[] = {
    "get", "set", "call", "callv", "connect", "disconnect", "emit_signal", "free", "get_class", "is_class",
    "has_method", "has_signal", "notification", "to_string", "get_script", "set_script", "get_meta", "set_meta",
    "has_meta", "remove_meta", "get_instance_id", "is_queued_for_deletion", "init_ref", "reference", "unreference",
    "get_reference_count", "tr", "tr_n", "property_get_revert", "get_property_list", "propagate_notification", "new",
    "script", "get_method_list", "set_deferred", "call_deferred", NULL};

/* What a SceneTree has: a function of `main.gd` with one of these names replaces the engine's. */
static const char *const TREE_NAMES[] = {
    "_init", "new",     "add_user_signal", "auto_accept_quit", "call", "call_deferred", "call_group", "call_group_flags", "callv",
    "can_translate_messages", "cancel_free", "change_scene_to_file", "change_scene_to_node",
    "change_scene_to_packed", "connect", "create_timer", "create_tween", "current_scene", "debug_collisions_hint",
    "debug_navigation_hint", "debug_paths_hint", "disconnect", "edited_scene_root", "emit_signal", "free", "get",
    "get_class", "get_current_scene", "get_edited_scene_root", "get_first_node_in_group", "get_frame",
    "get_incoming_connections", "get_indexed", "get_instance_id", "get_meta", "get_meta_list",
    "get_method_argument_count", "get_method_list", "get_multiplayer", "get_node_count", "get_node_count_in_group",
    "get_nodes_in_group", "get_processed_tweens", "get_property_list", "get_root", "get_script",
    "get_signal_connection_list", "get_signal_list", "get_translation_domain", "has_connections", "has_group",
    "has_meta", "has_method", "has_signal", "has_user_signal", "is_accessibility_enabled",
    "is_accessibility_supported", "is_auto_accept_quit", "is_blocking_signals", "is_class", "is_connected",
    "is_debugging_collisions_hint", "is_debugging_navigation_hint", "is_debugging_paths_hint",
    "is_multiplayer_poll_enabled", "is_paused", "is_physics_interpolation_enabled", "is_queued_for_deletion",
    "is_quit_on_go_back", "multiplayer_poll", "node_added", "node_configuration_warning_changed", "node_removed",
    "node_renamed", "notification", "notify_group", "notify_group_flags", "notify_property_list_changed",
    "on_request_permissions_result", "paused", "physics_frame", "physics_interpolation", "process_frame",
    "property_can_revert", "property_get_revert", "property_list_changed", "queue_delete", "quit_on_go_back",
    "reload_current_scene", "remove_meta", "remove_user_signal", "root", "scene_changed", "script_changed", "set",
    "set_auto_accept_quit", "set_block_signals", "set_current_scene", "set_debug_collisions_hint",
    "set_debug_navigation_hint", "set_debug_paths_hint", "set_deferred", "set_edited_scene_root", "set_group",
    "set_group_flags", "set_indexed", "set_message_translation", "set_meta", "set_multiplayer",
    "set_multiplayer_poll_enabled", "set_pause", "set_physics_interpolation_enabled", "set_quit_on_go_back",
    "set_script", "set_translation_domain", "to_string", "tr", "tr_n", "tree_changed", "tree_process_mode_changed",
    "unload_current_scene", NULL};

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static int cmp_name(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

static bool godot_name(const char *name) {
    return bsearch(&name, GODOT_NAMES, sizeof GODOT_NAMES / sizeof *GODOT_NAMES, sizeof *GODOT_NAMES, cmp_name) != NULL;
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)A;
    (void)funcs;
    (void)dests;
    (void)out;
}

static const KitPack PACK = {"gdscript", false, glue};

typedef struct {
    const IrType *ret;           /* return type of the function being written */
    int try_depth;               /* > 0: an error leaves with `break` (inside a try), else with `return` */
    const IrNode *no_hoist;      /* the call a statement checks itself (`var x = f()` then the check) */
} Gd;

#define GD(d) ((Gd *)(d)->lang)

static bool is_failing_kind(const IrNode *n) {
    return n->k == IR_CALL || n->k == IR_METHODCALL || n->k == IR_NEW || n->k == IR_STATICCALL || n->k == IR_SUPERCALL;
}

/* Does evaluating x call something that can raise? (_nodes(x) does not enter lambdas; an Unpack's children are its
 * lowered statements, which hold its value.) */
static bool fails(const IrNode *x) {
    if (!x) return false;
    if ((is_failing_kind(x) && x->fails) || x->k == IR_RAISE) return true;
    if (x->k == IR_LAMBDA) return false;
    IrList kids = {0};
    ir_children(x, &kids);
    bool out = false;
    for (size_t i = 0; i < kids.count && !out; ++i) out = fails(kids.items[i]);
    md_vec_free(&kids);
    return out;
}

static bool fails_list(const IrList *xs) {
    for (size_t i = 0; i < xs->count; ++i)
        if (fails(xs->items[i])) return true;
    return false;
}

static bool ends(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    bool out = false;
    if (flat.count) {
        const IrNode *s = flat.items[flat.count - 1];
        if (s->k == IR_MATCH) {
            IrList lowered = {0};
            kit_lower_match(d->A, s, &lowered);
            out = ends(d, &lowered);
            md_vec_free(&lowered);
        } else if (s->k == IR_RETURN || s->k == IR_RAISE) {
            out = true;
        } else if (s->k == IR_IF) {
            out = s->orelse.count && ends(d, &s->then) && ends(d, &s->orelse);
        } else if (s->k == IR_TRY) {
            out = ends(d, &s->body) && ends(d, &s->handler);
        }
    }
    md_vec_free(&flat);
    return out;
}

/* ------------------------------------------------------------------------------------------------ names */

static const char *cname(Dyn *d, const char *name) {
    return godot_name(name) || in_list(RESERVED, name) ? DF(d, "%s_", name) : name;
}

static const char *var(Dyn *d, const char *name) { return IS(name, "_") ? "_v" : d->ops.ident(d, name); }

static const char *ident(Dyn *d, const char *name) {
    return dyn_hides_function(d, name, TREE_NAMES) ? DF(d, "%s_", name) : dyn_base_ident(d, name);
}

static const char *mname(Dyn *d, const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    const char *n = d->ops.ident(d, name);
    return in_list(MEMBER_RESERVED, n) ? DF(d, "%s_", n) : n;
}

static const char *fieldname(Dyn *d, const char *name) {
    const char *n = d->ops.ident(d, name);
    return in_list(MEMBER_RESERVED, n) ? DF(d, "%s_", n) : n;
}

/* A constructor's parameter for a field. Its name differs from the field's own: `new` -> field `new_`, input `new__`. */
static const char *field_input(Dyn *d, const char *name) {
    const char *n = d->ops.var(d, name);
    return DF(d, "%s_", in_list(MEMBER_RESERVED, n) ? fieldname(d, name) : n);
}

static bool is_tuple(Dyn *d, const IrType *ty) {
    if (ty->kind != TY_NAMED) return false;
    const IrClass *c = md_map_get(&d->m->classes, ty->name);
    return c && c->is_tuple;
}

/* A type annotation (`: int`), for the types GDScript checks cheaply; others stay Variant. */
static const char *t(const IrType *ty) {
    if (!ty) return "";
    if (ir_teq(ty, T_INT)) return ": int";
    if (ir_teq(ty, T_FLOAT)) return ": float";
    if (ir_teq(ty, T_STR)) return ": String";
    if (ir_teq(ty, T_BOOL)) return ": bool";
    return "";
}

static const char *rt_ret(const IrType *ty) {
    if (ir_teq(ty, T_NONE)) return " -> void";
    if (ir_teq(ty, T_INT)) return " -> int";
    if (ir_teq(ty, T_FLOAT)) return " -> float";
    if (ir_teq(ty, T_STR)) return " -> String";
    if (ir_teq(ty, T_BOOL)) return " -> bool";
    return "";
}

static const char *dummy(const IrType *ty) {
    if (ir_teq(ty, T_INT)) return "0";
    if (ir_teq(ty, T_FLOAT)) return "0.0";
    if (ir_teq(ty, T_STR)) return "\"\"";
    if (ir_teq(ty, T_BOOL)) return "false";
    return "null";
}

static const char *const_ref(Dyn *d, const char *name) { return DF(d, "Program.%s", d->ops.ident(d, name)); }

static void doc(Dyn *d, const char *text) { dyn_doc(d, text, "##"); }

/* ------------------------------------------------------------------------------------------------ errors */

static const char *exit_stmt(Dyn *d) {
    if (GD(d)->try_depth) return "break";
    return ir_teq(GD(d)->ret, T_NONE) ? "return" : DF(d, "return %s", dummy(GD(d)->ret));
}

static void check(Dyn *d) {
    DW(d, "if Mdc.failed():");
    kw_in(d->w);
    DW(d, exit_stmt(d));
    kw_out(d->w);
}

/* ------------------------------------------------------------------------------------------------ statements */

static void block(Dyn *d, const IrList *stmts) {
    size_t start = d->w->lines.count;
    dyn_base_block(d, stmts);
    if (d->w->lines.count == start) DW(d, "pass");
}

static void body(Dyn *d, const IrList *stmts, const IrType *ret) {
    Gd saved = *GD(d);
    GD(d)->ret = ret;
    GD(d)->try_depth = 0;
    size_t start = d->w->lines.count;
    d->ops.block(d, stmts);
    if (!ir_teq(ret, T_NONE) && !ends(d, stmts)) DW(d, DF(d, "return %s", dummy(ret)));
    if (d->w->lines.count == start) DW(d, "pass");
    GD(d)->ret = saved.ret;
    GD(d)->try_depth = saved.try_depth;
}

static void after_loop(Dyn *d, const IrNode *s) {
    /* Inside a try, an error leaves a loop with `break`: then leave the try too. */
    if (GD(d)->try_depth && fails_list(&s->body)) check(d);
}

static void stmt(Dyn *d, const IrNode *s) {
    if (s->k == IR_RETURN && s->value && is_failing_kind(s->value)) {
        GD(d)->no_hoist = s->value;   /* the caller checks: return the call as it is */
        d->ops.line(d, DF(d, "return %s", D0(d, s->value)));
        return;
    }
    if (s->k == IR_VARDECL || s->k == IR_EXPRSTMT) {   /* (an assignment must not happen when the call fails) */
        const IrNode *value = s->k == IR_EXPRSTMT ? s->expr : s->value;
        bool top = is_failing_kind(value) && value->fails;
        if (top) GD(d)->no_hoist = value;
        dyn_base_stmt(d, s);
        if (top) check(d);
        return;
    }
    if (s->k == IR_RAISE) {
        d->ops.line(d, DF(d, "Mdc.raise_error(%s)", D0(d, s->msg)));
        d->ops.line(d, exit_stmt(d));
        return;
    }
    if (s->k == IR_WHILE && fails(s->cond)) {
        DW(d, "while true:");
        kw_in(d->w);
        DW(d, DF(d, "if not %s:", DE(d, s->cond, A_)));
        DW(d, "\tbreak");
        d->ops.block(d, &s->body);
        kw_out(d->w);
        after_loop(d, s);
        return;
    }
    dyn_base_stmt(d, s);
    if (s->k == IR_WHILE || s->k == IR_FORRANGE || s->k == IR_FOREACH) after_loop(d, s);
}

static void if_chain(Dyn *d, const IrNode *s) {
    DW(d, DF(d, "if %s:", D0(d, s->cond)));
    kw_in(d->w);
    d->ops.block(d, &s->then);
    kw_out(d->w);
    const IrList *rest = &s->orelse;
    while (rest->count == 1 && rest->items[0]->k == IR_IF && !fails(rest->items[0]->cond)) {
        DW(d, DF(d, "elif %s:", D0(d, rest->items[0]->cond)));
        kw_in(d->w);
        d->ops.block(d, &rest->items[0]->then);
        kw_out(d->w);
        rest = &rest->items[0]->orelse;
    }
    if (rest->count) {
        DW(d, "else:");
        kw_in(d->w);
        d->ops.block(d, rest);
        kw_out(d->w);
    }
}

static void close_(Dyn *d) { (void)d; }

static void if_then(Dyn *d, const char *cond, const char *action) {
    DW(d, DF(d, "if %s:", cond));
    kw_in(d->w);
    d->ops.line(d, action);
    kw_out(d->w);
}

static const char *while_open(Dyn *d, const char *c) { return DF(d, "while %s:", c); }

static const char *for_range_open(Dyn *d, const IrNode *s) {
    const char *v = d->ops.var(d, s->var);
    if (s->has_step_const && s->step_const == 1) {
        if (s->start->k == IR_CONST && s->start->cv == CV_INT && s->start->i == 0)
            return DF(d, "for %s in range(%s):", v, D0(d, s->stop));
        const char *a = D0(d, s->start);
        return DF(d, "for %s in range(%s, %s):", v, a, D0(d, s->stop));
    }
    /* range() wraps around past the largest int: a step that could get there goes through the runtime's range */
    if (s->has_step_const && s->step_const && !kit_range_wraps(s)) {
        const char *a = D0(d, s->start);
        const char *b = D0(d, s->stop);
        return DF(d, "for %s in range(%s, %s, %lld):", v, a, b, (long long)s->step_const);
    }
    const char *a = D0(d, s->start);
    const char *b = D0(d, s->stop);
    return DF(d, "for %s in Mdc.range_of(%s, %s, %s):", v, a, b, D0(d, s->step));
}

static const char *foreach_open(Dyn *d, const IrNode *s) {
    const char *it = DE(d, s->iter, A_);
    const char *v = d->ops.var(d, s->vars.items[0]);
    if (IS(s->kind, "items") || IS(s->kind, "keys")) return DF(d, "for %s in %s.keys():", v, it);
    if (IS(s->kind, "values")) return DF(d, "for %s in %s.values():", v, it);
    if (IS(s->kind, "list") && s->iter->ty->kind == TY_SET) return DF(d, "for %s in %s.keys():", v, it);
    return DF(d, "for %s in %s:", v, it);
}

static void loop_body(Dyn *d, const IrList *b, const IrNode *s) {
    if (s && s->k == IR_FOREACH && IS(s->kind, "items")) {
        const char *v1 = d->ops.var(d, s->vars.items[1]);
        const char *it = DE(d, s->iter, A_);
        d->ops.line(d, DF(d, "var %s = %s[%s]", v1, it, d->ops.var(d, s->vars.items[0])));
    }
    d->ops.block(d, b);
}

static const char *continue_(Dyn *d) {
    (void)d;
    return "continue";
}

static void try_(Dyn *d, const IrNode *s) {
    DW(d, "while true:  # try");
    kw_in(d->w);
    GD(d)->try_depth += 1;
    d->ops.block(d, &s->body);
    GD(d)->try_depth -= 1;
    DW(d, "break");
    kw_out(d->w);
    DW(d, s->var ? DF(d, "if Mdc.failed():  # except Error as %s", s->var) : "if Mdc.failed():  # except Error");
    kw_in(d->w);
    DW(d, s->var ? DF(d, "var %s = Mdc.take()", d->ops.var(d, s->var)) : "Mdc.take()");
    d->ops.block(d, &s->handler);
    kw_out(d->w);
}

static const char *decl(Dyn *d, const char *name, const char *value, const IrNode *s) {
    return DF(d, "var %s%s = %s", d->ops.var(d, name), t(s ? s->vtype : NULL), value);
}

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX && IS(target->recv, "dict")) {
        const char *obj = DE(d, target->obj, A_);
        const char *index = D0(d, target->index);
        d->ops.line(d, DF(d, "%s[%s] = %s", obj, index, D0(d, value)));
    } else if (target->k == IR_INDEX) {
        const char *obj = D0(d, target->obj);
        const char *index = D0(d, target->index);
        d->ops.line(d, RT(d, "set_at", obj, index, D0(d, value)));
    } else {
        const char *tg = D0(d, target);
        d->ops.line(d, DF(d, "%s = %s", tg, D0(d, value)));
    }
}

static void aug_assign(Dyn *d, const IrNode *s) {
    const IrNode *tg = s->target;
    if (tg->k == IR_NAME || tg->k == IR_FIELDGET) {
        if (IS(s->op, "+") && tg->ty->kind == TY_LIST) {
            const char *code = DE(d, tg, A_);
            d->ops.line(d, DF(d, "%s.append_array(%s)", code, D0(d, s->value)));
            return;
        }
        bool num = ir_teq(tg->ty, T_INT) || ir_teq(tg->ty, T_FLOAT);
        if (((IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) && num) || (IS(s->op, "+") && ir_teq(tg->ty, T_STR))) {
            const char *code = D0(d, tg);
            d->ops.line(d, DF(d, "%s %s= %s", code, s->op, D0(d, s->value)));
            return;
        }
    }
    dyn_base_aug_assign(d, s);
}

/* ------------------------------------------------------------------------------------------------ expressions */

static DEx e_plain(Dyn *d, const IrNode *x) {
    if (x->k == IR_NEW) {
        const IrClass *c = md_map_get(&d->m->classes, x->cls);
        if (c && c->is_tuple) {
            IrList args = {0};
            dyn_new_args(d, x, &args);
            IrStrs items = dyn_exprs(d, &args);
            const char *s = DF(d, "[%s, Mdc.TUPLE]", kit_join(d->A, &items, ", "));
            md_vec_free(&items);
            md_vec_free(&args);
            return (DEx){s, A_};
        }
    }
    if (x->k == IR_FIELDGET && is_tuple(d, x->obj->ty))
        return (DEx){DF(d, "%s[%d]", DE(d, x->obj, A_), atoi(x->name + 1)), A_};
    if (x->k == IR_FIELDGET) return (DEx){DF(d, "%s.%s", DE(d, x->obj, A_), fieldname(d, x->name)), A_};
    if (x->k == IR_SETLIT) {
        IrStrs keys = dyn_exprs(d, &x->elems);
        bool dup = false;
        for (size_t i = 0; i < keys.count && !dup; ++i)
            for (size_t j = 0; j < i && !dup; ++j) dup = IS(keys.items[i], keys.items[j]);
        const char *s;
        if (dup) {   /* Godot rejects a literal that repeats a key */
            s = DF(d, "Mdc.set_of([%s])", kit_join(d->A, &keys, ", "));
        } else {
            IrStrs parts = {0};
            for (size_t i = 0; i < keys.count; ++i) md_vec_push(&parts, DF(d, "%s: true", keys.items[i]));
            s = DF(d, "{%s}", kit_join(d->A, &parts, ", "));
            md_vec_free(&parts);
        }
        md_vec_free(&keys);
        return (DEx){s, A_};
    }
    if (x->k == IR_DICTLIT) {
        IrStrs ks = {0}, pairs = {0}, flat = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = D0(d, x->keys.items[i]);
            const char *v = D0(d, x->values.items[i]);
            md_vec_push(&ks, k);
            md_vec_push(&pairs, DF(d, "%s: %s", k, v));
            md_vec_push(&flat, DF(d, "%s, %s", k, v));
        }
        bool dup = false;
        for (size_t i = 0; i < ks.count && !dup; ++i)
            for (size_t j = 0; j < i && !dup; ++j) dup = IS(ks.items[i], ks.items[j]);
        const char *s = dup ? DF(d, "Mdc.dict_of([%s])", kit_join(d->A, &flat, ", ")) : DF(d, "{%s}", kit_join(d->A, &pairs, ", "));
        md_vec_free(&ks);
        md_vec_free(&pairs);
        md_vec_free(&flat);
        return (DEx){s, A_};
    }
    if (x->k == IR_FSTRING)                            /* a sum of strings: `f"a{n}".upper()` needs parentheses */
        return (DEx){dyn_base_fstring(d, x), x->parts.count > 1 ? kit_prec("+") : A_};
    if (x->k == IR_LISTLIT) {
        IrStrs items = dyn_exprs(d, &x->elems);
        const char *s = DF(d, "[%s]", kit_join(d->A, &items, ", "));
        md_vec_free(&items);
        return (DEx){s, A_};
    }
    return dyn_base_e_(d, x);
}

static DEx e_failing(Dyn *d, const IrNode *x) {
    Gd *g = GD(d);
    if (is_failing_kind(x) && x->fails && x != g->no_hoist) {
        const char *code = e_plain(d, x).s;
        const char *tv = d->ops.var(d, d->ops.fresh(d, "t"));
        DW(d, DF(d, "var %s = %s", tv, code));
        check(d);
        return (DEx){tv, A_};
    }
    if (x == g->no_hoist) g->no_hoist = NULL;
    if (x->k == IR_BOOLOP) {
        bool later = false;
        for (size_t i = 1; i < x->values.count; ++i) later = later || fails(x->values.items[i]);
        if (later) {
            const char *tv = d->ops.var(d, d->ops.fresh(d, "t"));
            DW(d, DF(d, "var %s: bool = %s", tv, D0(d, x->values.items[0])));
            for (size_t i = 1; i < x->values.count; ++i) {
                DW(d, IS(x->op, "and") ? DF(d, "if %s:", tv) : DF(d, "if not %s:", tv));
                kw_in(d->w);
                DW(d, DF(d, "%s = %s", tv, D0(d, x->values.items[i])));
                kw_out(d->w);
            }
            return (DEx){tv, A_};
        }
    }
    if (x->k == IR_IFEXP && (fails(x->then_x) || fails(x->else_x))) {
        const char *tv = d->ops.var(d, d->ops.fresh(d, "t"));
        DW(d, DF(d, "var %s", tv));
        DW(d, DF(d, "if %s:", D0(d, x->cond)));
        kw_in(d->w);
        DW(d, DF(d, "%s = %s", tv, D0(d, x->then_x)));
        kw_out(d->w);
        DW(d, "else:");
        kw_in(d->w);
        DW(d, DF(d, "%s = %s", tv, D0(d, x->else_x)));
        kw_out(d->w);
        return (DEx){tv, A_};
    }
    if (x->k == IR_LISTCOMP && (fails(x->elem) || (x->cond && fails(x->cond)))) {
        const char *tv = d->ops.var(d, d->ops.fresh(d, "t"));
        DW(d, DF(d, "var %s = []", tv));
        const char *v = d->ops.var(d, x->var);
        DW(d, DF(d, "for %s in %s:", v, d->ops.comp_source(d, x)));
        kw_in(d->w);
        if (x->cond) {
            DW(d, DF(d, "if %s:", D0(d, x->cond)));
            kw_in(d->w);
            DW(d, DF(d, "%s.append(%s)", tv, D0(d, x->elem)));
            kw_out(d->w);
        } else {
            DW(d, DF(d, "%s.append(%s)", tv, D0(d, x->elem)));
        }
        kw_out(d->w);
        if (g->try_depth) check(d);
        return (DEx){tv, A_};
    }
    return e_plain(d, x);
}

/* A call that can fail is a statement before the expression, so what must happen before it is one too. */
static DEx e_(Dyn *d, const IrNode *x) {
    DEx r = e_failing(d, x);
    if (!kit_marked(&d->order.early, x)) return r;
    const char *tv = d->ops.var(d, d->ops.fresh(d, "t"));
    DW(d, DF(d, "var %s = %s", tv, r.s));
    return (DEx){tv, A_};
}

static const char *rt(Dyn *d, const char *fn, const IrStrs *args) {
    if (IS(fn, "str")) fn = "str_of";
    else if (IS(fn, "floor")) fn = "floor_int";
    else if (IS(fn, "ceil")) fn = "ceil_int";
    else if (IS(fn, "range")) fn = "range_of";
    return DF(d, "Mdc.%s(%s)", fn, kit_join(d->A, args, ", "));
}

static const char *call(Dyn *d, const char *fn, const IrStrs *args) { return DF(d, "Program.%s(%s)", fn, kit_join(d->A, args, ", ")); }
static const char *field(Dyn *d, const char *obj, const char *name) { return DF(d, "%s.%s", obj, fieldname(d, name)); }

static const char *mcall(Dyn *d, const char *obj, const char *meth, const IrStrs *args) {
    return DF(d, "%s.%s(%s)", obj, meth, kit_join(d->A, args, ", "));
}

static const char *new_(Dyn *d, const char *cls, const IrStrs *args) {
    return DF(d, "%s.new(%s)", cname(d, cls), kit_join(d->A, args, ", "));
}

static const char *static_call(Dyn *d, const char *cls, const char *meth, const IrStrs *args) {
    return DF(d, "%s.%s(%s)", cname(d, cls), meth, kit_join(d->A, args, ", "));
}

static const char *enum_member(Dyn *d, const char *enum_, const char *member) { return DF(d, "%s.%s", cname(d, enum_), member); }

static const char *super_call(Dyn *d, const IrNode *x) {
    IrStrs args = dyn_exprs(d, &x->args);
    const char *s = DF(d, "super.%s(%s)", d->ops.mname(d, x->method), kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static const char *lambda_(Dyn *d, const IrStrs *params, const char *b, const IrNode *x) {
    if (x && ir_teq(x->lbody->ty, T_NONE))   /* GDScript won't return the result of a void call */
        return DF(d, "func(%s): %s", kit_join(d->A, params, ", "), b);
    return DF(d, "func(%s): return %s", kit_join(d->A, params, ", "), b);
}

static const char *func_ref(Dyn *d, const char *name, const IrNode *x) {
    IrStrs ps = {0};
    for (size_t i = 0; i < x->params.count; ++i) md_vec_push(&ps, d->ops.var(d, x->params.items[i]->name));
    const char *s = DF(d, "func(%s): return %s", kit_join(d->A, &ps, ", "), d->ops.call(d, name, &ps));
    md_vec_free(&ps);
    return s;
}

static const char *call_value(Dyn *d, const char *f, const IrStrs *args) {
    return DF(d, "%s.call(%s)", f, kit_join(d->A, args, ", "));
}

static const char *comp_source(Dyn *d, const IrNode *x) {
    if (ir_teq(x->iter->ty, T_STR)) return RT(d, "chars", D0(d, x->iter));
    if (x->iter->ty->kind == TY_DICT || x->iter->ty->kind == TY_SET) return DF(d, "%s.keys()", DE(d, x->iter, A_));
    return DE(d, x->iter, A_);
}

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *v = d->ops.var(d, x->var);
    const char *out = d->ops.comp_source(d, x);
    if (x->cond) out = DF(d, "%s.filter(func(%s): return %s)", out, v, D0(d, x->cond));
    if (!(x->elem->k == IR_NAME && IS(x->elem->id, x->var))) out = DF(d, "%s.map(func(%s): return %s)", out, v, D0(d, x->elem));
    else if (!x->cond) out = DF(d, "%s.duplicate()", out);
    return out;
}

static const char *lit_str(Dyn *d, const char *s) { return dyn_json_str(d->A, s); }

static const char *lit_int(Dyn *d, int64_t v) {
    return v == INT64_MIN ? "(-9223372036854775807 - 1)" : DF(d, "%lld", (long long)v);
}

static const char *f64(Dyn *d, double v) {
    int64_t bits;
    memcpy(&bits, &v, sizeof bits);
    return bits == INT64_MIN ? "Mdc.f64(-9223372036854775807 - 1)" : DF(d, "Mdc.f64(%lld)", (long long)bits);
}

static const char *lit_float(Dyn *d, double v) {
    if (isinf(v)) return v > 0 ? "INF" : "-INF";
    if (isnan(v)) return "NAN";
    const char *r = kit_repr_float(d->A, v);
    /* Godot keeps one constant for 0.0 and -0.0 in a script, so whichever comes first wins. */
    if (IS(r, "-0.0")) return f64(d, v);
    size_t digits = 0;
    const char *p = r[0] == '-' ? r + 1 : r;
    const char *e = strchr(p, 'e');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    /* the digits with the point taken out and the zeros at both ends stripped */
    size_t lo = 0, hi = n;
    while (lo < hi && (p[lo] == '0' || p[lo] == '.')) {
        if (p[lo] == '0') ++lo;
        else break;
    }
    char buf[64];
    size_t m = 0;
    for (size_t i = 0; i < n && m < sizeof buf - 1; ++i)
        if (p[i] != '.') buf[m++] = p[i];
    buf[m] = 0;
    lo = 0;
    hi = m;
    while (lo < hi && buf[lo] == '0') ++lo;
    while (hi > lo && buf[hi - 1] == '0') --hi;
    digits = hi - lo;
    /* Godot's literal parser can be off by an ulp here; pass the exact bits instead. */
    if (e || digits > 15) return f64(d, v);
    return r;
}

static DEx fpow(Dyn *d, const char *a, const char *b) { return (DEx){DF(d, "%s ** %s", a, b), PREC_POW}; }

static const char *ifexp(Dyn *d, const char *c, const char *a, const char *b) { return DF(d, "%s if %s else %s", a, c, b); }

static const char *is_none(Dyn *d, const char *v, bool negate) { return DF(d, "%s %s null", v, negate ? "!=" : "=="); }

static DEx compare(Dyn *d, const IrNode *x) {
    if (IS(x->op, "in") || IS(x->op, "not in")) {
        const IrType *rt_ = x->right->ty;
        if (rt_->kind == TY_LIST && !d->ops.deep(d, rt_->elem) && !dyn_is_record(d, rt_->elem)) {
            const char *l = DE(d, x->left, PREC_CMP + 1);
            return (DEx){DF(d, "%s %s %s", l, x->op, DE(d, x->right, PREC_CMP + 1)), PREC_CMP};
        }
        if (rt_->kind == TY_LIST) {
            const char *r = D0(d, x->right);
            const char *s = RT(d, "contains", r, D0(d, x->left));
            return IS(x->op, "not in") ? (DEx){DF(d, "not %s", s), PREC_NOT} : (DEx){s, A_};
        }
        if (ir_teq(rt_, T_STR)) return dyn_base_compare(d, x);   /* "" in s is true; Godot's `in` says false */
        const char *l = DE(d, x->left, PREC_CMP + 1);
        return (DEx){DF(d, "%s %s %s", l, x->op, DE(d, x->right, PREC_CMP + 1)), PREC_CMP};
    }
    return dyn_base_compare(d, x);
}

static const char *dict_get(Dyn *d, const char *dict, const char *k) { return RT(d, "get_key", dict, k); }
static const char *list_get(Dyn *d, const char *xs, const char *i) { return RT(d, "at", xs, i); }
static const char *error_message(Dyn *d, const char *v) { return DF(d, "%s.message", v); }

static const char *length(Dyn *d, const char *v, const char *kind) {
    return IS(kind, "str") ? DF(d, "%s.length()", v) : DF(d, "%s.size()", v);
}

static const char *joined(Dyn *d, const IrList *xs) {
    IrStrs items = dyn_exprs(d, xs);
    const char *s = kit_join(d->A, &items, ", ");
    md_vec_free(&items);
    return s;
}

static DEx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    if (IS(n, "print")) {
        if (a->count == 1 && ir_teq(a->items[0]->ty, T_STR)) return (DEx){DF(d, "print(%s)", D0(d, a->items[0])), A_};
        return (DEx){DF(d, "Mdc.println([%s])", joined(d, a)), A_};
    }
    if (IS(n, "len")) {
        const IrType *ty = a->items[0]->ty;
        return (DEx){d->ops.length(d, DE(d, a->items[0], A_), ir_teq(ty, T_STR) ? "str" : "other"), A_};
    }
    if (IS(n, "str") && ir_teq(a->items[0]->ty, T_INT)) return (DEx){DF(d, "str(%s)", D0(d, a->items[0])), A_};
    if (IS(n, "abs"))
        return (DEx){DF(d, "%s(%s)", ir_teq(a->items[0]->ty, T_INT) ? "absi" : "absf", D0(d, a->items[0])), A_};
    if (IS(n, "float") && !ir_teq(a->items[0]->ty, T_STR)) return (DEx){DF(d, "float(%s)", D0(d, a->items[0])), A_};
    if (dyn_is_math(n) && !IS(n, "atan2")) return (DEx){DF(d, "Mdc.math_ok(%s(%s))", n, D0(d, a->items[0])), A_};
    if (IS(n, "atan2")) {
        const char *y = D0(d, a->items[0]);
        return (DEx){DF(d, "atan2(%s, %s)", y, D0(d, a->items[1])), A_};
    }
    /* not minf and maxf, which give the other operand for NaN and put -0.0 below 0.0: floats go to min_of and max_of */
    if ((IS(n, "min") || IS(n, "max")) && a->count == 2 && ir_teq(x->ty, T_INT)) {
        const char *p = D0(d, a->items[0]);
        return (DEx){DF(d, "%si(%s, %s)", n, p, D0(d, a->items[1])), A_};
    }
    if ((IS(n, "min") || IS(n, "max")) && a->count > 1) return (DEx){DF(d, "Mdc.%s_of([%s])", n, joined(d, a)), A_};
    if (IS(n, "set_items")) return (DEx){DF(d, "%s.keys()", DE(d, a->items[0], A_)), A_};
    if (IS(n, "range")) return (DEx){DF(d, "range(%s)", joined(d, a)), A_};
    return dyn_base_builtin(d, x);
}

static const char *to_str(Dyn *d, const IrNode *ex) {
    if (ir_teq(ex->ty, T_INT)) return DF(d, "str(%s)", D0(d, ex));
    return RT(d, "str_of", D0(d, ex));
}

static DEx bmethod(Dyn *d, const IrNode *x) {
    const IrNode *o = x->obj;
    const char *n = x->name;
    const IrList *a = &x->args;
    const char *O = DE(d, o, A_);
    IrStrs args = dyn_exprs(d, a);
    const char *a0 = args.count ? args.items[0] : NULL;
    const char *J = kit_join(d->A, &args, ", ");
    DEx out = {NULL, A_};
    if (IS(n, "sort_by")) {
        out.s = dyn_rt_obj(d, "sort_by", o, &args);
    } else if (IS(x->recv, "str")) {
        static const char *const simple[][2] = {{"upper", "to_upper()"}, {"lower", "to_lower()"}, {"strip", "strip_edges()"},
                                                {"lstrip", "strip_edges(true, false)"}, {"rstrip", "strip_edges(false, true)"}};
        for (size_t i = 0; i < sizeof simple / sizeof *simple && !out.s; ++i)
            if (IS(n, simple[i][0])) out.s = DF(d, "%s.%s", O, simple[i][1]);
        if (out.s) {
        } else if (IS(n, "startswith")) out.s = DF(d, "%s.begins_with(%s)", O, a0);
        else if (IS(n, "endswith")) out.s = DF(d, "%s.ends_with(%s)", O, a0);
        else if (IS(n, "find")) out.s = DF(d, "Mdc.str_find(%s, %s)", O, a0);
        else if (IS(n, "split")) out.s = a->count ? RT(d, "str_split", D0(d, o), a0) : RT(d, "str_split_ws", D0(d, o));
        else if (IS(n, "join")) out.s = DF(d, "%s.join(PackedStringArray(%s))", O, a0);
        else out.s = dyn_rt_obj(d, DF(d, "str_%s", n), o, &args);
    } else if (IS(x->recv, "list")) {
        const char *m = IS(n, "append") ? "append" : IS(n, "extend") ? "append_array" : IS(n, "clear") ? "clear"
                      : IS(n, "reverse") ? "reverse" : NULL;
        out.s = m ? DF(d, "%s.%s(%s)", O, m, J) : dyn_rt_obj(d, n, o, &args);
    } else if (IS(x->recv, "set")) {
        if (IS(n, "add")) out = (DEx){DF(d, "%s[%s] = true", O, a0), 0};
        else if (IS(n, "discard")) out.s = DF(d, "%s.erase(%s)", O, a0);
        else if (IS(n, "clear")) out.s = DF(d, "%s.clear()", O);
        else if (IS(n, "remove")) out.s = dyn_rt_obj(d, "set_remove", o, &args);
        else out.s = dyn_rt_obj(d, DF(d, "set_%s", n), o, &args);
    } else if (IS(n, "get")) {
        out.s = DF(d, "%s.get(%s)", O, J);
    } else if (IS(n, "keys") || IS(n, "values")) {
        out.s = DF(d, "%s.%s()", O, n);
    } else if (IS(n, "pop")) {
        out.s = dyn_rt_obj(d, "dict_pop", o, &args);
    } else if (IS(n, "clear")) {
        out.s = DF(d, "%s.clear()", O);
    } else {
        dyn_unimplemented(d, DF(d, "dict.%s", n));
    }
    md_vec_free(&args);
    return out;
}

/* ------------------------------------------------------------------------------------------------ module */

static void enum_(Dyn *d, const IrEnum *e) {
    const char *n = cname(d, e->name);
    doc(d, e->doc);
    DW(d, DF(d, "class %s:", n));
    kw_in(d->w);
    DW(d, "var name: String");
    DW(d, "var value: int");
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "static var %s := %s.new(\"%s\", %lld)", e->members.items[i].name, n, e->members.items[i].name,
                 (long long)e->members.items[i].value));
    kw_empty(d->w);
    DW(d, "func _init(name_: String, value_: int) -> void:");
    DW(d, "\tname = name_");
    DW(d, "\tvalue = value_");
    kw_empty(d->w);
    DW(d, "func _to_string() -> String:");
    DW(d, DF(d, "\treturn \"%s.\" + name", e->name));
    kw_out(d->w);
    kw_empty(d->w);
    kw_empty(d->w);
}

static const IrFunc *root_decl(Dyn *d, const char *owner, const IrFunc *f) {
    const IrFunc *root = f;
    const IrClass *c = md_map_get(&d->m->classes, owner);
    while (c->base) {
        c = md_map_get(&d->m->classes, c->base->name);
        const IrFunc *g = md_map_get(&c->methods, f->name);
        if (g) root = g;
    }
    return root;
}

static void func(Dyn *d, const IrFunc *f, const IrClass *owner, bool static_) {
    doc(d, f->doc);
    const IrFunc *root = !owner || f->static_ ? f : root_decl(d, owner->name, f);
    IrStrs params = {0};
    for (size_t i = 0; i < root->params.count && i < f->params.count; ++i)
        md_vec_push(&params, DF(d, "%s%s", d->ops.var(d, f->params.items[i]->name), t(root->params.items[i]->type)));
    const char *name = owner ? d->ops.mname(d, f->name) : d->ops.ident(d, f->name);
    const char *ret = IS(f->name, "__str__") ? " -> String" : rt_ret(root->ret);
    DW(d, DF(d, "%sfunc %s(%s)%s:", static_ || f->static_ ? "static " : "", name, kit_join(d->A, &params, ", "), ret));
    md_vec_free(&params);
    kw_in(d->w);
    if (f->abstract) {
        DW(d, DF(d, "Mdc.panic(\"abstract method %s is not implemented\")", f->name));
        if (!ir_teq(f->ret, T_NONE)) DW(d, DF(d, "return %s", dummy(f->ret)));
    } else {
        body(d, &f->body, f->ret);
    }
    kw_out(d->w);
    kw_empty(d->w);
}

static void cls(Dyn *d, const IrClass *c) {
    MdArena *A = d->A;
    if (ir_is_interface(c)) {
        IrStrs names = {0};
        md_map_each(&c->methods, me) md_vec_push(&names, me->key);
        DW(d, DF(d, "# interface %s: %s (duck typed)", c->name, names.count ? kit_join(A, &names, ", ") : "no methods"));
        md_vec_free(&names);
        kw_empty(d->w);
        return;
    }
    doc(d, c->doc);
    const char *name = cname(d, c->name);
    if (c->interfaces.count) {
        IrStrs names = {0};
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&names, c->interfaces.items[i]->name);
        DW(d, DF(d, "# implements %s", kit_join(A, &names, ", ")));
        md_vec_free(&names);
    }
    DW(d, DF(d, "class %s%s:", name, c->base ? DF(d, " extends %s", cname(d, c->base->name)) : ""));
    kw_in(d->w);
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "var %s%s", fieldname(d, c->fields.items[i]->name), t(c->fields.items[i]->type)));
    if (c->fields.count) kw_empty(d->w);
    IrFields order = {0};
    dyn_ctor_order(d, c->name, &order);
    IrStrs sig = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&sig, DF(d, "%s%s", field_input(d, order.items[i]->name), t(order.items[i]->type)));
    DW(d, DF(d, "func _init(%s) -> void:", kit_join(A, &sig, ", ")));
    md_vec_free(&sig);
    md_vec_free(&order);
    kw_in(d->w);
    Gd saved = *GD(d);
    GD(d)->ret = T_NONE;
    GD(d)->try_depth = 0;
    size_t start = d->w->lines.count;
    if (c->base) {
        IrFields base_order = {0};
        dyn_ctor_order(d, c->base->name, &base_order);
        IrStrs args = {0};
        for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&args, field_input(d, base_order.items[i]->name));
        DW(d, DF(d, "super(%s)", kit_join(A, &args, ", ")));
        md_vec_free(&args);
        md_vec_free(&base_order);
    }
    for (size_t i = 0; i < c->fields.count; ++i)
        DW(d, DF(d, "%s = %s", fieldname(d, c->fields.items[i]->name), field_input(d, c->fields.items[i]->name)));
    DynRules rs = {0};
    d->ops.rules(d, c, &rs);
    for (size_t i = 0; i < rs.count; ++i) {
        DW(d, DF(d, "if %s:", rs.items[i].cond));
        DW(d, DF(d, "\tMdc.raise_error(%s)", d->ops.lit_str(d, rs.items[i].msg)));
        DW(d, "\treturn");
    }
    md_vec_free(&rs);
    if (c->post_init) d->ops.block(d, &c->post_init->body);
    if (d->w->lines.count == start) DW(d, "pass");
    GD(d)->ret = saved.ret;
    GD(d)->try_depth = saved.try_depth;
    kw_out(d->w);
    kw_empty(d->w);
    md_map_each(&c->methods, me) func(d, me->value, c, false);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!dyn_has_str(d, c->name)) {
        IrStrs parts = {0};
        md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s(", c->name)));
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&parts, d->ops.lit_str(d, DF(d, "%s%s=", i == 0 ? "" : ", ", fields.items[i]->name)));
            md_vec_push(&parts, DF(d, "Mdc.repr(%s)", fieldname(d, fields.items[i]->name)));
        }
        md_vec_push(&parts, d->ops.lit_str(d, ")"));
        DW(d, "func _to_string() -> String:");
        DW(d, DF(d, "\treturn %s", kit_join(A, &parts, " + ")));
        kw_empty(d->w);
        md_vec_free(&parts);
    }
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) {
        IrStrs conds = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            const char *fnm = fieldname(d, fields.items[i]->name);
            md_vec_push(&conds, DF(d, "Mdc.eq(%s, other.%s)", fnm, fnm));
        }
        DW(d, "func mdcEq(other) -> bool:");
        DW(d, DF(d, "\treturn other is %s%s", name, conds.count ? DF(d, " and %s", kit_join(A, &conds, " and ")) : ""));
        kw_empty(d->w);
        md_vec_free(&conds);
    }
    md_vec_free(&fields);
    kw_out(d->w);
    kw_empty(d->w);
}

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    DW(d, DF(d, "# %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, "# Run: godot --headless --no-header --script main.gd   (Godot 4.3+)");
    DW(d, "extends SceneTree");
    kw_empty(d->w);
    DW(d, "const Mdc = preload(\"mdc.gd\")");
    kw_empty(d->w);
    kw_empty(d->w);
    md_map_each(&m->enums, ee) enum_(d, ee->value);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i)
        if (!order.items[i]->is_tuple) cls(d, order.items[i]);
    md_vec_free(&order);
    DW(d, "class Program:");
    kw_in(d->w);
    md_map_each(&m->consts, ce) {
        const IrConst *k = ce->value;
        DW(d, DF(d, "static var %s%s = %s", d->ops.ident(d, k->name), t(k->type), D0(d, k->value)));
    }
    if (m->consts.live) kw_empty(d->w);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (!f->native) func(d, f, NULL, true);
    }
    DW(d, "static func main() -> void:");
    kw_in(d->w);
    body(d, &m->main, T_NONE);
    kw_out(d->w);
    IrStrs top = {0}, lines = {0};
    kit_native_source(d->A, m, &PACK, d->spec, "#", NULL, false, &top, &lines);
    if (lines.count) {
        kw_empty(d->w);
        for (size_t i = 0; i < lines.count; ++i) DW(d, lines.items[i]);
    }
    md_vec_free(&top);
    md_vec_free(&lines);
    kw_out(d->w);
    kw_empty(d->w);
    kw_empty(d->w);
    DW(d, "func _initialize() -> void:");
    kw_in(d->w);
    DW(d, "Program.main()");
    DW(d, "if Mdc.failed():");
    DW(d, "\tprinterr(\"error: \" + Mdc.err)");
    DW(d, "\tquit(1)");
    DW(d, "else:");
    DW(d, "\tquit()");
    kw_out(d->w);
    return kw_text(d->w);
}

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.gd", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.gd");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Gd *g = md_alloc(A, sizeof(Gd));
    memset(g, 0, sizeof *g);
    g->ret = T_NONE;
    d->lang = g;
    d->indent_unit = "\t";
    d->comment = "#";
    d->reserved = RESERVED;
    d->self_ref = "self";
    d->TRUE_ = "true";
    d->FALSE_ = "false";
    d->NONE_LIT = "null";
    d->AND = "and";
    d->OR = "or";
    d->NOT = "not ";
    d->FOLD_FLOAT_CONSTANTS = true;   /* Godot folds them itself, then keeps one constant for 0.0 and -0.0 */
    d->w = kw_new(A, d->indent_unit);
    DynOps *o = &d->ops;
    o->ident = ident;
    o->var = var;
    o->mname = mname;
    o->const_ref = const_ref;
    o->block = block;
    o->stmt = stmt;
    o->if_chain = if_chain;
    o->close = close_;
    o->if_then = if_then;
    o->while_open = while_open;
    o->for_range_open = for_range_open;
    o->foreach_open = foreach_open;
    o->loop_body = loop_body;
    o->continue_ = continue_;
    o->try_ = try_;
    o->decl = decl;
    o->assign = assign;
    o->aug_assign = aug_assign;
    o->e_ = e_;
    o->rt = rt;
    o->call = call;
    o->field = field;
    o->mcall = mcall;
    o->new_ = new_;
    o->static_call = static_call;
    o->enum_member = enum_member;
    o->super_call = super_call;
    o->lambda_ = lambda_;
    o->func_ref = func_ref;
    o->call_value = call_value;
    o->listcomp = listcomp;
    o->comp_source = comp_source;
    o->lit_str = lit_str;
    o->lit_int = lit_int;
    o->lit_float = lit_float;
    o->fpow = fpow;
    o->ifexp = ifexp;
    o->is_none = is_none;
    o->compare = compare;
    o->dict_get = dict_get;
    o->list_get = list_get;
    o->error_message = error_message;
    o->length = length;
    o->builtin = builtin;
    o->to_str = to_str;
    o->bmethod = bmethod;
    dyn_func_names(d);
    kit_order(A, m, &d->order);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static const char *sig(Dyn *d, const IrFunc *f) { return DF(d, "static func %s(%s)", f->name, dyn_params(d, f)); }

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, sig); }

static char *find_godot(const MdHost *host) {
    return bk_find_tool(host, (const char *const[]){"godot", "godot4", "Godot", NULL}, NULL);
}

static char *available(const MdHost *host) {
    char *godot = find_godot(host);
    if (!godot) return bk_strdup("no godot on PATH (install Godot 4.3+)");
    char *version = host->capture((const char *const[]){godot, "--version", NULL});
    free(godot);
    const char *v = version ? version : "";
    while (*v == ' ' || *v == '\t' || *v == '\n' || *v == '\r') ++v;
    char text[128];
    snprintf(text, sizeof text, "%s", v);
    size_t n = strlen(text);
    while (n && (text[n - 1] == ' ' || text[n - 1] == '\t' || text[n - 1] == '\n' || text[n - 1] == '\r')) text[--n] = 0;
    free(version);
    int major, minor;
    char tail;
    char buf[200];
    /* out.split(".")[:2] as ints */
    if (sscanf(text, "%d.%d%c", &major, &minor, &tail) < 2 || (sscanf(text, "%d.%d%c", &major, &minor, &tail) == 3 && tail != '.')) {
        snprintf(buf, sizeof buf, "could not read the Godot version ('%s')", text);
        return bk_strdup(buf);
    }
    if (major < 4 || (major == 4 && minor < 3)) {
        snprintf(buf, sizeof buf, "Godot %s is too old (needs 4.3+)", text);
        return bk_strdup(buf);
    }
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)project;
    (void)extra;
    bk_cmd_reset();
    char *godot = find_godot(host);
    const char *tool = bk_keep(godot ? godot : "godot");
    free(godot);
    return (MdRunCommands){NULL, NULL, bk_argv(tool, "--headless", "--no-header", "--script", bk_keepf("%s/main.gd", out_dir), "--", NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};
static const char *const TAGS[] = {"gd", "godot", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "gdscript", "GDScript", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "#", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
