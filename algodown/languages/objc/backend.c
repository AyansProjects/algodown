/* Algodown core -> Objective-C (Foundation, ARC): `main.m` plus the runtime `mdc.h` / `mdc.m`. A port of the
 * reference compiler's languages/objc/backend.py.
 *
 * Classes are Objective-C classes (`@interface Dog : Animal`, properties for fields, `initWith...:` for the
 * constructor), interfaces are protocols, enums are classes with one object per member (`Level.MID`), records and
 * tuples compare by value (`isEqual:` / `hash`). Free functions are C functions. `int`, `float` and `bool` are
 * `long long`, `double` and `BOOL` wherever the type is known; inside lists, dicts, sets, generics and optionals
 * they are NSNumbers (`@(x)`, `[x longLongValue]`). Strings are NSStrings, indexed by code point through the
 * runtime; `None` is `MdcNone` (NSNull, so a list can hold it). Lambdas are blocks (`^id(NSNumber *x) {...}`),
 * errors are exceptions (`@throw [MdcError withMessage:...]`, `@try` / `@catch (MdcError *e)`).
 *
 * Every expression is written in its natural form with its C type (code()); num() and obj() convert. */
#include "../../core/dynamic.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "runtime_files.h"

#define A_ PREC_ATOM

static const char *const NAMES[][2] = {
    {"__add__", "op_add"}, {"__sub__", "op_sub"}, {"__mul__", "op_mul"}, {"__truediv__", "op_div"}, {"__lt__", "op_lt"},
    {"__le__", "op_le"}, {"__gt__", "op_gt"}, {"__ge__", "op_ge"}, {"__eq__", "op_eq"}, {"__str__", "description"}};

static const char *const C_WORDS[] = {
    "auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum", "extern",
    "float", "for", "goto", "if", "inline", "int", "long", "register", "restrict", "return", "short", "signed",
    "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned", "void", "volatile", "while", "bool",
    "true", "false", "NULL", "main", "self", "super", "id", "YES", "NO", "nil", "Nil", "BOOL", "SEL", "IMP", "Class",
    "in", "out", "inout", "oneway", "bycopy", "byref", "instancetype", "Protocol", "Object", "abs", "exit", "free",
    "malloc", "printf", "puts", "time", "rand", "system", "signal", "raise", "remove", "rename", "index", "round",
    "floor", "ceil", "pow", "sqrt", "exp", "log", "log10", "sin", "cos", "tan", "asin", "acos", "atan", "atan2",
    "sinh", "cosh", "tanh", "fabs", "fmod", "trunc", "isnan", "isinf", "nearbyint", "signbit", "copysign", "strtod",
    "strtoll", "strcmp", "strchr", "atoi", "snprintf", "fputs", "fputc", "fflush", "stdout", "stderr", "stdin",
    "errno", "assert", "INFINITY", "NAN", "INT64_MIN", "INT64_MAX", "MIN", "MAX", "pascal", "asm", "typeof",
    "fortran", "far", "near", "static_assert", NULL};
/* Functions of the system that Foundation declares, besides the C library's. */
static const char *const FOUNDATION[] = {
    "clock_get_res", "clock_set_attributes", "clock_set_res", "clock_set_time", "clock_sleep", "clock_sleep_trap",
    "host_check_multiuser_mode", "host_default_memory_manager", "host_get_atm_diagnostic_flag",
    "host_get_boot_info", "host_get_clock_control", "host_get_clock_service", "host_get_exception_ports",
    "host_get_io_main", "host_get_multiuser_config_flags", "host_get_special_port", "host_info",
    "host_kernel_version", "host_lockgroup_info", "host_page_size", "host_priv_statistics", "host_processor_info",
    "host_processor_set_priv", "host_processor_sets", "host_processors", "host_reboot", "host_request_notification",
    "host_security_create_task_token", "host_security_set_task_token", "host_set_atm_diagnostic_flag",
    "host_set_exception_ports", "host_set_multiuser_config_flags", "host_set_special_port", "host_statistics",
    "host_statistics64", "host_swap_exception_ports", "host_virtual_physical_table_info", "launch_activate_socket",
    "launch_data_alloc", "launch_data_array_get_count", "launch_data_array_get_index",
    "launch_data_array_set_index", "launch_data_copy", "launch_data_dict_get_count", "launch_data_dict_insert",
    "launch_data_dict_iterate", "launch_data_dict_lookup", "launch_data_dict_remove", "launch_data_free",
    "launch_data_get_bool", "launch_data_get_errno", "launch_data_get_fd", "launch_data_get_integer",
    "launch_data_get_opaque", "launch_data_get_opaque_size", "launch_data_get_real", "launch_data_get_string",
    "launch_data_get_type", "launch_data_new_bool", "launch_data_new_fd", "launch_data_new_integer",
    "launch_data_new_opaque", "launch_data_new_real", "launch_data_new_string", "launch_data_set_bool",
    "launch_data_set_fd", "launch_data_set_integer", "launch_data_set_opaque", "launch_data_set_real",
    "launch_data_set_string", "launch_get_fd", "launch_msg", "lock_set_create", "lock_set_destroy",
    "processor_assign", "processor_control", "processor_exit", "processor_get_assignment", "processor_info",
    "processor_set_create", "processor_set_default", "processor_set_destroy", "processor_set_info",
    "processor_set_max_priority", "processor_set_policy_control", "processor_set_policy_disable",
    "processor_set_policy_enable", "processor_set_stack_usage", "processor_set_statistics", "processor_set_tasks",
    "processor_set_tasks_with_flavor", "processor_set_threads", "processor_start", "semaphore_create",
    "semaphore_destroy", "semaphore_signal", "semaphore_signal_all", "semaphore_signal_thread",
    "semaphore_timedwait", "semaphore_timedwait_signal", "semaphore_wait", "semaphore_wait_signal", "slot_name",
    "task_assign", "task_assign_default", "task_create", "task_create_identity_token", "task_get_assignment",
    "task_get_emulation_vector", "task_get_exc_guard_behavior", "task_get_exception_ports", "task_get_special_port",
    "task_get_state", "task_identity_token_get_task_port", "task_info", "task_inspect", "task_policy",
    "task_policy_get", "task_policy_set", "task_purgable_info", "task_register_hardened_exception_handler",
    "task_resume", "task_resume2", "task_sample", "task_self_trap", "task_set_emulation",
    "task_set_emulation_vector", "task_set_exc_guard_behavior", "task_set_exception_ports", "task_set_info",
    "task_set_phys_footprint_limit", "task_set_policy", "task_set_port_space", "task_set_ras_pc",
    "task_set_special_port", "task_set_state", "task_suspend", "task_suspend2", "task_swap_exception_ports",
    "task_terminate", "task_test_async_upcall_propagation", "task_test_sync_upcall", "task_threads", "task_wire",
    "task_zone_info", "thread_abort", "thread_abort_safely", "thread_adopt_exception_handler", "thread_assign",
    "thread_assign_default", "thread_convert_thread_state", "thread_create", "thread_create_running",
    "thread_depress_abort", "thread_get_assignment", "thread_get_exception_ports", "thread_get_special_port",
    "thread_get_state", "thread_info", "thread_policy", "thread_policy_get", "thread_policy_set", "thread_resume",
    "thread_resume2", "thread_sample", "thread_set_exception_ports", "thread_set_policy", "thread_set_special_port",
    "thread_set_state", "thread_suspend", "thread_suspend2", "thread_swap_exception_ports", "thread_switch",
    "thread_terminate", "thread_wire", "uuid_clear", "uuid_compare", "uuid_copy", "uuid_generate",
    "uuid_generate_random", "uuid_generate_time", "uuid_is_null", "uuid_parse", "uuid_unparse",
    "uuid_unparse_lower", "uuid_unparse_upper", "vm_allocate", "vm_allocate_cpm", "vm_behavior_set", "vm_copy",
    "vm_deallocate", "vm_inherit", "vm_map", "vm_map_64", "vm_map_exec_lockdown", "vm_map_page_query",
    "vm_mapped_pages_info", "vm_msync", "vm_protect", "vm_purgable_control", "vm_read", "vm_read_list",
    "vm_read_overwrite", "vm_reallocate", "vm_region", "vm_region_64", "vm_region_recurse", "vm_region_recurse_64",
    "vm_remap", "vm_remap_new", "vm_wire", "vm_write", NULL};

/* names NSObject already gives a meaning (as a method or property) */
static const char *const NSOBJECT[] = {
    "description", "hash", "superclass", "class", "debugDescription", "isProxy", "zone", "retainCount", "dealloc",
    "finalize", "autorelease", "release", "retain", "load", "initialize", "isEqual", "copy", "mutableCopy", "new",
    "alloc", "init", "self", "value", "name", "member", "items", "message", NULL};

/* type names Foundation already declares (MacTypes.h, the Objective-C runtime): a class can't reuse them */
static const char *const TAKEN[] = {
    "AbsoluteTime", "Boolean", "Byte", "ByteCount", "ByteOffset", "BytePtr", "Duration", "Fixed", "FixedPoint",
    "FixedPtr", "FixedRect", "Float32", "Float32Point", "Float64", "Float80", "Float96", "FourCharCode", "Fract",
    "Handle", "ItemCount", "LangCode", "LogicalAddress", "NumVersion", "OSErr", "OSStatus", "OSType", "OptionBits",
    "PhysicalAddress", "Point", "PointPtr", "ProcHandle", "ProcessSerialNumber", "Ptr", "Rect", "RegionCode",
    "ResType", "SInt16", "SInt32", "SInt64", "SInt8", "ScriptCode", "ShortFixed", "SignedByte", "Size",
    "StrFileName", "StringHandle", "StringPtr", "Style", "StyleField", "TimeBase", "TimeRecord", "TimeScale",
    "TimeValue", "TimeValue64", "UInt16", "UInt32", "UInt64", "UInt8", "UTF16Char", "UTF32Char", "UTF8Char",
    "UniChar", "UniCharCount", "UnicodeScalarValue", "UnsignedFixed", "UnsignedWide", "VersRec", "Protocol", "Object",
    "Class", "Method", "Ivar", "Category", "Property", "SEL", "IMP", "BOOL", "Nil", "Block", "Exception", NULL};

static bool in_list(const char *const *list, const char *s) {
    for (size_t i = 0; list[i]; ++i)
        if (IS(list[i], s)) return true;
    return false;
}

static bool starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

/* OWNED: Cocoa's naming rule for owned results, `^(new|copy|mutableCopy|alloc|init)([^a-z]|$)` */
static bool owned(const char *name) {
    static const char *const heads[] = {"new", "copy", "mutableCopy", "alloc", "init"};
    for (size_t i = 0; i < sizeof heads / sizeof *heads; ++i) {
        size_t n = strlen(heads[i]);
        if (!strncmp(name, heads[i], n) && !(name[n] >= 'a' && name[n] <= 'z')) return true;
    }
    return false;
}

static bool word_char(unsigned char c) {
    return c >= 0x80 || c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* SIMPLE.fullmatch(code): `[A-Za-z_][\w.]*` */
static bool simple(const char *s) {
    unsigned char c = (unsigned char)s[0];
    if (!(c >= 0x80 || c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) return false;
    for (const unsigned char *p = (const unsigned char *)s + 1; *p; ++p)
        if (!word_char(*p) && *p != '.') return false;
    return true;
}

/* `-?\d+(\.\d+)?([eE][-+]?\d+)?` */
static bool number_text(const char *s) {
    const char *p = s;
    if (*p == '-') ++p;
    if (!isdigit((unsigned char)*p)) return false;
    while (isdigit((unsigned char)*p)) ++p;
    if (*p == '.') {
        ++p;
        if (!isdigit((unsigned char)*p)) return false;
        while (isdigit((unsigned char)*p)) ++p;
    }
    if (*p == 'e' || *p == 'E') {
        ++p;
        if (*p == '-' || *p == '+') ++p;
        if (!isdigit((unsigned char)*p)) return false;
        while (isdigit((unsigned char)*p)) ++p;
    }
    return *p == 0;
}

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    (void)funcs;
    for (size_t i = 0; i < dests->count; ++i)
        if (md_ends_with(dests->items[i], ".h")) md_vec_push(out, md_format(A, "#import \"%s\"", dests->items[i]));
}

static const KitPack PACK = {"objc", false, glue};

typedef struct {
    const char *cn, *ct;
} Slot;

typedef struct {
    MD_VEC(MdMap) scopes;        /* Algodown name -> Slot * */
    const char *ret;
    const IrClass *cls_now;
} Oc;

#define OC(d) ((Oc *)(d)->lang)

/* (code, its C type, precedence) */
typedef struct {
    const char *s, *ct;
    int p;
} Cx;

static bool prim(const char *ct) { return IS(ct, "long long") || IS(ct, "double") || IS(ct, "BOOL"); }

static const char *unbox_sel_of(const IrType *t) {
    if (!t) return NULL;
    if (ir_teq(t, T_INT)) return "longLongValue";
    if (ir_teq(t, T_FLOAT)) return "doubleValue";
    if (ir_teq(t, T_BOOL)) return "boolValue";
    return NULL;
}

/* ------------------------------------------------------------------------------------------------ text */

static const char *objc_str(Dyn *d, const char *s) {
    MdBuf b = {0};
    md_buf_put(&b, "@\"");
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        unsigned char c = *p;
        if (c == '\\' || c == '"') {
            md_buf_putc(&b, '\\');
            md_buf_putc(&b, (char)c);
        } else if (c == '\n') md_buf_put(&b, "\\n");
        else if (c == '\t') md_buf_put(&b, "\\t");
        else if (c == '\r') md_buf_put(&b, "\\r");
        else if (c < 32 || c == 127) md_buf_printf(&b, "\\x%02x\"\"", c);
        else md_buf_putc(&b, (char)c);
    }
    md_buf_putc(&b, '"');
    char *r = md_buf_take(&b, d->A);
    md_buf_free(&b);
    return r;
}

/* Text for inside a format string literal. */
static const char *fmt_text(Dyn *d, const char *s) {
    const char *q = objc_str(d, s);
    size_t n = strlen(q);
    return kit_replace(d->A, md_strndup(d->A, q + 2, n - 3), "%", "%%");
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

/* Does the block give `name` a new value? */
static bool assigns(const IrList *body, const char *name) {
    for (size_t i = 0; i < body->count; ++i) {
        const IrNode *s = body->items[i];
        if ((s->k == IR_ASSIGN || s->k == IR_AUGASSIGN) && s->target->k == IR_NAME && IS(s->target->id, name)) return true;
        if (s->k == IR_VARDECL && IS(s->name, name)) return true;
        if (s->k >= IR_CONST) continue;
        if (assigns(&s->then, name) || assigns(&s->orelse, name) || assigns(&s->body, name) || assigns(&s->handler, name))
            return true;
        if (s->k == IR_MATCH)
            for (size_t j = 0; j < s->cases.count; ++j)
                if (assigns(s->cases.items[j].body, name)) return true;
    }
    return false;
}

/* ------------------------------------------------------------------------------------------------ names and types */

static const char *ident(Dyn *d, const char *name) {
    return in_list(C_WORDS, name) || starts(name, "mdc_") || starts(name, "Mdc") || starts(name, "NS") || dyn_c_library_name(d, name) ||
           dyn_hides_function(d, name, FOUNDATION) ? DF(d, "%s_", name) : name;
}

/* A class, protocol or enum name. */
static const char *cname(Dyn *d, const char *name) {
    return in_list(TAKEN, name) || starts(name, "Mdc") || starts(name, "NS") ? DF(d, "%s_", name) : name;
}

static const char *prop(Dyn *d, const char *name) {
    if (in_list(C_WORDS, name) || in_list(NSOBJECT, name) || owned(name) || starts(name, "mdc"))
        return !owned(name) ? DF(d, "%s_", name) : DF(d, "the_%s", name);
    return name;
}

static const char *mname(Dyn *d, const char *name) {
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; ++i)
        if (IS(NAMES[i][0], name)) return NAMES[i][1];
    if (in_list(C_WORDS, name) || in_list(NSOBJECT, name) || owned(name) || starts(name, "mdc"))
        return !owned(name) ? DF(d, "%s_", name) : DF(d, "do_%s", name);
    return name;
}

static const char *member_name(Dyn *d, const char *m) { return in_list(NSOBJECT, m) ? prop(d, m) : m; }

static const char *ctype_r(Dyn *d, const IrType *t, bool ret) {
    if (!t) return "id";
    if (ir_teq(t, T_INT)) return "long long";
    if (ir_teq(t, T_FLOAT)) return "double";
    if (ir_teq(t, T_BOOL)) return "BOOL";
    if (ir_teq(t, T_STR)) return "NSString *";
    if (ir_teq(t, T_NONE)) return ret ? "void" : "id";
    switch (t->kind) {
    case TY_LIST: return "MdcList *";
    case TY_DICT: return "MdcDict *";
    case TY_SET: return "MdcSet *";
    case TY_OPT: {
        const char *inner = ctype_r(d, t->elem, false);
        return prim(inner) ? "NSNumber *" : inner;
    }
    case TY_FUNC: return DF(d, "MdcF%zu", t->nargs);
    case TY_NAMED: {
        if (md_map_has(&d->m->enums, t->name)) return DF(d, "%s *", cname(d, t->name));
        const IrClass *c = md_map_get(&d->m->classes, t->name);
        if (c && ir_is_interface(c)) return DF(d, "id<%s>", cname(d, t->name));
        if (c) return DF(d, "%s *", cname(d, t->name));
        return "id";
    }
    default: return "id";
    }
}

static const char *ctype(Dyn *d, const IrType *t) { return ctype_r(d, t, false); }

static const char *boxed_ctype(Dyn *d, const IrType *t) {
    const char *c = ctype(d, t);
    return prim(c) ? "NSNumber *" : c;
}

static const char *decl(Dyn *d, const char *ct, const char *name) {
    return DF(d, "%s%s%s", ct, md_ends_with(ct, "*") ? "" : " ", name);
}

static void push(Dyn *d) { md_vec_push(&OC(d)->scopes, (MdMap){0}); }

static void pop(Dyn *d) {
    Oc *oc = OC(d);
    md_map_free(&md_vec_last(&oc->scopes));
    oc->scopes.count -= 1;
}

static const char *declare(Dyn *d, const char *name, const char *ct) {
    const char *cn = IS(name, "_") ? "_v" : ident(d, name);
    Slot *s = md_alloc(d->A, sizeof(Slot));
    s->cn = cn;
    s->ct = ct;
    md_map_set(&md_vec_last(&OC(d)->scopes), name, s);
    return cn;
}

static const Slot *lookup(Dyn *d, const char *name) {
    Oc *oc = OC(d);
    for (size_t i = oc->scopes.count; i-- > 0;) {
        const Slot *s = md_map_get(&oc->scopes.items[i], name);
        if (s) return s;
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------------------ signatures */

static void root_visit(Dyn *d, const char *cn, const char *owner, const IrFunc *f, MdMap *seen, const IrFunc **root) {
    const IrClass *c = md_map_get(&d->m->classes, cn);
    if (!c || md_map_has(seen, cn)) return;
    md_map_set(seen, cn, NULL);
    const IrFunc *g = md_map_get(&c->methods, f->name);
    if (g && !IS(cn, owner)) *root = g;
    if (c->base) root_visit(d, c->base->name, owner, f, seen, root);
    for (size_t i = 0; i < c->interfaces.count; ++i) root_visit(d, c->interfaces.items[i]->name, owner, f, seen, root);
}

/* The first declaration of a method up the chain (an override repeats its exact types). */
static const IrFunc *root_decl(Dyn *d, const char *owner, const IrFunc *f) {
    const IrFunc *root = f;
    MdMap seen = {0};
    root_visit(d, owner, owner, f, &seen, &root);
    md_map_free(&seen);
    return root;
}

static const IrFunc *method_decl(Dyn *d, const char *cls, const char *name) {
    IrClass *owner = NULL;
    IrFunc *method = NULL;
    if (!ir_find_method(d->m, cls, name, &owner, &method)) return NULL;
    return root_decl(d, owner->name, method);
}

static IrStrs sig_params(Dyn *d, const IrFunc *f) {
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&ps, ctype(d, f->params.items[i]->type));
    return ps;
}

static const char *sig_ret(Dyn *d, const IrFunc *f) { return ctype_r(d, f->ret, true); }

static const char *selector_decl(Dyn *d, const IrFunc *f, const IrFunc *root, const IrStrs *names) {
    IrStrs ps = sig_params(d, root);
    const char *head = DF(d, "(%s)%s", sig_ret(d, root), mname(d, f->name));
    const char *out = head;
    if (f->params.count) {
        IrStrs parts = {0};
        md_vec_push(&parts, DF(d, "%s:(%s)%s", head, ps.items[0], names->items[0]));
        for (size_t i = 1; i < f->params.count && i < ps.count && i < names->count; ++i)
            md_vec_push(&parts, DF(d, "%s:(%s)%s", ident(d, f->params.items[i]->name), ps.items[i], names->items[i]));
        out = kit_join(d->A, &parts, " ");
        md_vec_free(&parts);
    }
    md_vec_free(&ps);
    return out;
}

static const char *send(Dyn *d, const char *recv, const IrFunc *f, const IrStrs *args) {
    const char *m = mname(d, f->name);
    if (!args->count) return DF(d, "[%s %s]", recv, m);
    IrStrs parts = {0};
    md_vec_push(&parts, DF(d, "%s:%s", m, args->items[0]));
    for (size_t i = 1; i < f->params.count && i < args->count; ++i)
        md_vec_push(&parts, DF(d, "%s:%s", ident(d, f->params.items[i]->name), args->items[i]));
    const char *s = DF(d, "[%s %s]", recv, kit_join(d->A, &parts, " "));
    md_vec_free(&parts);
    return s;
}

static const char *conv(Dyn *d, const IrNode *x, const char *ct);

static IrStrs call_args(Dyn *d, const IrStrs *params, const IrList *args) {
    IrStrs out = {0};
    for (size_t i = 0; i < args->count && i < params->count; ++i) md_vec_push(&out, conv(d, args->items[i], params->items[i]));
    return out;
}

static const char *init_head(Dyn *d, const IrFields *order) {
    if (!order->count) return "init";
    const char *p = prop(d, order->items[0]->name);
    char first = p[0];
    if (first >= 'a' && first <= 'z') first = (char)(first - 'a' + 'A');
    return DF(d, "initWith%c%s", first, p + 1);
}

static const char *init_call(Dyn *d, const char *cn, const IrStrs *args, const char *recv) {
    IrFields order = {0};
    dyn_ctor_order(d, cn, &order);
    const char *s;
    if (!order.count) {
        s = DF(d, "[%s init]", recv);
    } else {
        IrStrs parts = {0};
        md_vec_push(&parts, DF(d, "%s:%s", init_head(d, &order), args->items[0]));
        for (size_t i = 1; i < order.count && i < args->count; ++i)
            md_vec_push(&parts, DF(d, "%s:%s", prop(d, order.items[i]->name), args->items[i]));
        s = DF(d, "[%s %s]", recv, kit_join(d->A, &parts, " "));
        md_vec_free(&parts);
    }
    md_vec_free(&order);
    return s;
}

static const IrField *field_decl(Dyn *d, const char *cls, const char *name) {
    IrFields fs = {0};
    ir_all_fields(d->m, cls, &fs);
    const IrField *out = NULL;
    for (size_t i = 0; i < fs.count && !out; ++i)
        if (IS(fs.items[i]->name, name)) out = fs.items[i];
    md_vec_free(&fs);
    return out;
}

/* ------------------------------------------------------------------------------------------------ expressions */

static Cx code(Dyn *d, const IrNode *x);

static const char *paren(Dyn *d, const char *s, int p, int prec) { return p < prec ? DF(d, "(%s)", s) : s; }

static const char *unbox_sel(Dyn *d, const char *s, const char *ct, const char *sel) {
    if (simple(s) && !IS(ct, "id")) return DF(d, "%s.%s", s, sel);
    return DF(d, "[%s %s]", s, sel);
}

/* C code for the int / float / bool expression x. */
static const char *num(Dyn *d, const IrNode *x, int prec) {
    Cx c = code(d, x);
    if (prim(c.ct)) return paren(d, c.s, c.p, prec);
    const char *sel = unbox_sel_of(x->ty);
    if (!sel && x->ty->kind == TY_OPT) sel = unbox_sel_of(x->ty->elem);
    return unbox_sel(d, c.s, c.ct, sel ? sel : "longLongValue");
}

static const char *unbox_code(Dyn *d, const char *s, const char *ct, const IrType *ty) {
    if (!prim(ct)) return s;
    const char *sel = unbox_sel_of(ty);
    return DF(d, "[%s %s]", s, sel ? sel : "longLongValue");
}

static const char *box_code(Dyn *d, const char *s, const char *ct) {
    if (IS(ct, "BOOL")) {
        if (IS(s, "YES")) return "@YES";
        if (IS(s, "NO")) return "@NO";
        return DF(d, "[NSNumber numberWithBool:%s]", s);
    }
    if (prim(ct)) {
        if (number_text(s)) return s[0] != '-' ? DF(d, "@%s", s) : DF(d, "@(%s)", s);
        return DF(d, "@(%s)", s);
    }
    return s;
}

/* Objective-C code for x as an object. */
static const char *obj(Dyn *d, const IrNode *x) {
    Cx c = code(d, x);
    return box_code(d, c.s, c.ct);
}

static const char *conv(Dyn *d, const IrNode *x, const char *ct) { return prim(ct) ? num(d, x, 0) : obj(d, x); }
static const char *cond(Dyn *d, const IrNode *x) { return num(d, x, 0); }

static const char *fmt_arg(Dyn *d, const IrNode *ex, const char **arg) {
    const IrType *t = ex->ty;
    if (ir_teq(t, T_STR)) {
        *arg = obj(d, ex);
        return "%@";
    }
    if (ir_teq(t, T_INT)) {
        /* %lld reads a long long: a bare literal (or arithmetic on literals) is only an int in a variadic call */
        *arg = ex->k == IR_NAME ? num(d, ex, 0) : DF(d, "(long long)%s", num(d, ex, A_));
        return "%lld";
    }
    if (ir_teq(t, T_FLOAT)) {
        *arg = DF(d, "mdc_float_repr(%s)", num(d, ex, 0));
        return "%@";
    }
    if (ir_teq(t, T_BOOL)) {
        *arg = DF(d, "mdc_bool_str(%s)", num(d, ex, 0));
        return "%@";
    }
    *arg = DF(d, "mdc_str(%s)", obj(d, ex));
    return "%@";
}

static const char *fstring(Dyn *d, const IrParts *parts) {
    MdBuf fmt = {0};
    IrStrs args = {0};
    for (size_t i = 0; i < parts->count; ++i) {
        const IrPart *part = &parts->items[i];
        if (part->text) {
            md_buf_put(&fmt, fmt_text(d, part->text));
            continue;
        }
        if (part->spec && *part->spec) {
            md_buf_printf(&fmt, "%%.%df", atoi(part->spec + 1));
            md_vec_push(&args, num(d, part->expr, 0));
        } else {
            const char *arg;
            md_buf_put(&fmt, fmt_arg(d, part->expr, &arg));
            md_vec_push(&args, arg);
        }
    }
    const char *f = fmt.data ? md_buf_take(&fmt, d->A) : "";
    md_buf_free(&fmt);
    const char *s = !args.count ? DF(d, "@\"%s\"", kit_replace(d->A, f, "%%", "%"))
                                : DF(d, "[NSString stringWithFormat:@\"%s\", %s]", f, kit_join(d->A, &args, ", "));
    md_vec_free(&args);
    return s;
}

static void flat_concat(const IrNode *e, IrList *out) {
    if (e->k == IR_BINOP && ir_teq(e->ty, T_STR) && IS(e->op, "+")) {
        flat_concat(e->left, out);
        flat_concat(e->right, out);
    } else {
        md_vec_push(out, (IrNode *)e);
    }
}

static const char *concat_code(Dyn *d, const IrNode *x) {
    IrList parts = {0};
    flat_concat(x, &parts);
    const char *s;
    if (parts.count == 2 && parts.items[0]->k != IR_CONST && parts.items[1]->k != IR_CONST) {
        const char *a = obj(d, parts.items[0]);
        s = DF(d, "[%s stringByAppendingString:%s]", a, obj(d, parts.items[1]));
    } else {
        IrParts ps = {0};
        for (size_t i = 0; i < parts.count; ++i) {
            const IrNode *p = parts.items[i];
            if (p->k == IR_CONST && p->cv == CV_STR) md_vec_push(&ps, ((IrPart){p->s, NULL, NULL}));
            else md_vec_push(&ps, ((IrPart){NULL, (IrNode *)p, ""}));
        }
        s = fstring(d, &ps);
        md_vec_free(&ps);
    }
    md_vec_free(&parts);
    return s;
}

static Cx method_call(Dyn *d, const IrNode *x) {
    const IrFunc *f = method_decl(d, x->cls, x->method);
    if (!f) dyn_unimplemented(d, DF(d, "%s.%s", x->cls, x->method));
    IrStrs ps = sig_params(d, f);
    const char *r = sig_ret(d, f);
    const char *recv = obj(d, x->obj);
    Cx out;
    if (IS(x->method, "__str__")) {
        out = (Cx){DF(d, "[%s description]", recv), "NSString *", A_};
    } else {
        IrStrs args = call_args(d, &ps, &x->args);
        out = (Cx){send(d, recv, f, &args), r, A_};
        md_vec_free(&args);
    }
    md_vec_free(&ps);
    return out;
}

static Cx binop_code(Dyn *d, const IrNode *x) {
    const char *op = x->op;
    const IrType *ty = x->ty;
    if (ir_teq(ty, T_STR)) {
        if (IS(op, "+")) return (Cx){concat_code(d, x), "NSString *", A_};
        const char *a = obj(d, x->left);
        return (Cx){DF(d, "mdc_repeat(%s, %s)", a, num(d, x->right, 0)), "NSString *", A_};
    }
    if (ty->kind == TY_LIST) {
        const char *a = obj(d, x->left);
        return (Cx){DF(d, "[%s concat:%s]", a, obj(d, x->right)), "MdcList *", A_};
    }
    const char *ct = ctype(d, ty);
    if (IS(op, "+") || IS(op, "-") || IS(op, "*")) {
        int p = kit_prec(op);
        const char *a = num(d, x->left, p);
        return (Cx){DF(d, "%s %s %s", a, op, num(d, x->right, p + 1)), ct, p};
    }
    const char *a = num(d, x->left, 0);
    const char *b = num(d, x->right, 0);
    bool i = ir_teq(ty, T_INT);
    if (IS(op, "/")) return (Cx){DF(d, "mdc_div(%s, %s)", a, b), "double", A_};
    if (IS(op, "//")) return (Cx){DF(d, "mdc_floordiv%s(%s, %s)", i ? "" : "_f", a, b), ct, A_};
    if (IS(op, "%")) return (Cx){DF(d, "mdc_mod%s(%s, %s)", i ? "" : "_f", a, b), ct, A_};
    if (IS(op, "**")) return (Cx){i ? DF(d, "mdc_ipow(%s, %s)", a, b) : DF(d, "pow(%s, %s)", a, b), ct, A_};
    dyn_unimplemented(d, op);
}

static bool is_num_type(const IrType *t) { return ir_teq(t, T_INT) || ir_teq(t, T_FLOAT) || ir_teq(t, T_BOOL); }

static Cx compare_code(Dyn *d, const IrNode *x) {
    const char *op = x->op;
    const IrType *lt = x->left->ty, *rt_ = x->right->ty;
    int p = PREC_CMP;
    if (IS(op, "in") || IS(op, "not in")) {
        const char *neg = IS(op, "not in") ? "!" : "";
        if (ir_teq(rt_, T_STR)) {
            const char *r = obj(d, x->right);
            return (Cx){DF(d, "%smdc_str_contains(%s, %s)", neg, r, obj(d, x->left)), "BOOL", PREC_NOT};
        }
        const char *r = obj(d, x->right);
        const char *a = obj(d, x->left);
        const char *m = rt_->kind == TY_DICT ? "hasKey" : "contains";
        return (Cx){DF(d, "%s[%s %s:%s]", neg, r, m, a), "BOOL", *neg ? PREC_NOT : A_};
    }
    if ((IS(op, "==") || IS(op, "!=")) && (d->ops.deep(d, lt) || d->ops.deep(d, rt_))) {
        const char *a = obj(d, x->left);
        return (Cx){DF(d, "%smdc_eq(%s, %s)", IS(op, "!=") ? "!" : "", a, obj(d, x->right)), "BOOL", PREC_NOT};
    }
    if (is_num_type(lt) && is_num_type(rt_)) {
        const char *a = num(d, x->left, p + 1);
        return (Cx){DF(d, "%s %s %s", a, op, num(d, x->right, p + 1)), "BOOL", p};
    }
    if (ir_teq(lt, T_STR) && ir_teq(rt_, T_STR)) {
        const char *a = obj(d, x->left);
        const char *b = obj(d, x->right);
        if (IS(op, "==")) return (Cx){DF(d, "[%s isEqualToString:%s]", a, b), "BOOL", A_};
        if (IS(op, "!=")) return (Cx){DF(d, "![%s isEqualToString:%s]", a, b), "BOOL", PREC_NOT};
        return (Cx){DF(d, "mdc_strcmp(%s, %s) %s 0", a, b, op), "BOOL", p};
    }
    const char *a = obj(d, x->left);
    const char *b = obj(d, x->right);
    if (IS(op, "==") || IS(op, "!=")) return (Cx){DF(d, "%s %s %s", a, op, b), "BOOL", p};
    return (Cx){DF(d, "mdc_cmp(%s, %s) %s 0", a, b, op), "BOOL", p};
}

static const char *listcomp(Dyn *d, const IrNode *x) {
    const char *src = obj(d, x->iter);
    if (ir_teq(x->iter->ty, T_STR)) src = DF(d, "mdc_chars(%s)", src);
    else if (x->iter->ty->kind == TY_SET) src = DF(d, "[%s asList]", src);
    else if (x->iter->ty->kind == TY_DICT) src = DF(d, "[%s keys]", src);
    const char *vt = boxed_ctype(d, x->var_type);
    push(d);
    const char *v = declare(d, x->var, vt);
    if (x->cond) src = DF(d, "[%s filter:^BOOL(%s) { return %s; }]", src, decl(d, vt, v), cond(d, x->cond));
    if (x->elem->k == IR_NAME && IS(x->elem->id, x->var)) {
        pop(d);
        return x->cond ? src : DF(d, "[%s map:^id(id %s) { return %s; }]", src, v, v);
    }
    const char *out = DF(d, "[%s map:^id(%s) { return %s; }]", src, decl(d, vt, v), obj(d, x->elem));
    pop(d);
    return out;
}

static const char *lambda_code(Dyn *d, const IrNode *x) {
    if (x->ref) {
        const IrFunc *f = md_map_get(&d->m->funcs, x->ref);
        IrStrs ps = sig_params(d, f);
        const char *r = sig_ret(d, f);
        IrStrs names = {0};
        for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, DF(d, "a%zu", i));
        push(d);
        for (size_t i = 0; i < f->params.count; ++i) declare(d, names.items[i], boxed_ctype(d, f->params.items[i]->type));
        IrStrs args = {0};
        for (size_t i = 0; i < f->params.count; ++i)
            md_vec_push(&args, prim(ps.items[i]) ? DF(d, "%s.%s", names.items[i], unbox_sel_of(f->params.items[i]->type))
                                                 : names.items[i]);
        pop(d);
        const char *call = DF(d, "%s(%s)", ident(d, x->ref), kit_join(d->A, &args, ", "));
        IrStrs pdecl = {0};
        for (size_t i = 0; i < f->params.count; ++i)
            md_vec_push(&pdecl, decl(d, boxed_ctype(d, f->params.items[i]->type), names.items[i]));
        const char *params = pdecl.count ? kit_join(d->A, &pdecl, ", ") : "void";
        const char *s = IS(r, "void") ? DF(d, "^id(%s) { %s; return MdcNone; }", params, call)
                                      : DF(d, "^id(%s) { return %s; }", params, box_code(d, call, r));
        md_vec_free(&ps);
        md_vec_free(&names);
        md_vec_free(&args);
        md_vec_free(&pdecl);
        return s;
    }
    push(d);
    IrStrs ps = {0};
    for (size_t i = 0; i < x->params.count; ++i) {
        const char *ct = boxed_ctype(d, x->params.items[i]->type);
        md_vec_push(&ps, decl(d, ct, declare(d, x->params.items[i]->name, ct)));
    }
    const char *params = ps.count ? kit_join(d->A, &ps, ", ") : "void";
    const char *out = ir_teq(x->lbody->ty, T_NONE) ? DF(d, "^id(%s) { %s; return MdcNone; }", params, code(d, x->lbody).s)
                                                   : DF(d, "^id(%s) { return %s; }", params, obj(d, x->lbody));
    pop(d);
    md_vec_free(&ps);
    return out;
}

static const char *joined_objs(Dyn *d, const IrList *xs) {
    IrStrs items = {0};
    for (size_t i = 0; i < xs->count; ++i) md_vec_push(&items, obj(d, xs->items[i]));
    const char *s = kit_join(d->A, &items, ", ");
    md_vec_free(&items);
    return s;
}

static Cx builtin(Dyn *d, const IrNode *x) {
    const char *n = x->name;
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(n, "print")) {
        if (a->count == 1 && ir_teq(a0->ty, T_STR)) return (Cx){DF(d, "mdc_println(%s)", obj(d, a0)), "void", A_};
        IrStrs fmt = {0}, args = {0};
        for (size_t i = 0; i < a->count; ++i) {
            const char *arg;
            md_vec_push(&fmt, fmt_arg(d, a->items[i], &arg));
            md_vec_push(&args, arg);
        }
        Cx out = !a->count ? (Cx){"mdc_println(@\"\")", "void", A_}
                           : (Cx){DF(d, "mdc_println([NSString stringWithFormat:@\"%s\", %s])", kit_join(d->A, &fmt, " "),
                                     kit_join(d->A, &args, ", ")), "void", A_};
        md_vec_free(&fmt);
        md_vec_free(&args);
        return out;
    }
    if (IS(n, "read_line")) return (Cx){"mdc_read_line()", "NSString *", A_};
    if (IS(n, "arguments")) return (Cx){"mdc_arguments()", "MdcList *", A_};
    if (IS(n, "read_text")) return (Cx){DF(d, "mdc_read_text(%s)", obj(d, a0)), "NSString *", A_};
    if (IS(n, "write_text")) return (Cx){DF(d, "mdc_write_text(%s, %s)", obj(d, a0), obj(d, a->items[1])), "void", A_};
    if (IS(n, "file_exists")) return (Cx){DF(d, "mdc_file_exists(%s)", obj(d, a0)), "BOOL", A_};
    if (IS(n, "len")) {
        if (ir_teq(a0->ty, T_STR)) return (Cx){DF(d, "mdc_str_len(%s)", obj(d, a0)), "long long", A_};
        Cx o = code(d, a0);
        return (Cx){!IS(o.ct, "id") ? DF(d, "%s.len", paren(d, o.s, o.p, A_)) : DF(d, "[%s len]", o.s), "long long", A_};
    }
    if (IS(n, "str")) {
        if (ir_teq(a0->ty, T_STR)) return code(d, a0);
        const char *arg;
        const char *f = fmt_arg(d, a0, &arg);
        if (IS(f, "%@") && starts(arg, "mdc_")) return (Cx){arg, "NSString *", A_};
        return (Cx){DF(d, "[NSString stringWithFormat:@\"%s\", %s]", f, arg), "NSString *", A_};
    }
    if (IS(n, "repr")) return (Cx){DF(d, "mdc_repr(%s)", obj(d, a0)), "NSString *", A_};
    if (IS(n, "int")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_INT)) return code(d, a0);
        if (ir_teq(t, T_STR)) return (Cx){DF(d, "mdc_parse_int(%s)", obj(d, a0)), "long long", A_};
        if (ir_teq(t, T_BOOL)) return (Cx){DF(d, "(long long)%s", num(d, a0, A_)), "long long", PREC_NEG};
        return (Cx){DF(d, "mdc_to_int(%s)", num(d, a0, 0)), "long long", A_};
    }
    if (IS(n, "float")) {
        const IrType *t = a0->ty;
        if (ir_teq(t, T_STR)) return (Cx){DF(d, "mdc_parse_float(%s)", obj(d, a0)), "double", A_};
        if (ir_teq(t, T_FLOAT)) return code(d, a0);
        if (a0->k == IR_CONST && (a0->cv == CV_INT || a0->cv == CV_BOOL))
            return (Cx){kit_repr_float(d->A, a0->cv == CV_INT ? (double)a0->i : (a0->b ? 1.0 : 0.0)), "double", A_};
        return (Cx){DF(d, "(double)%s", num(d, a0, A_)), "double", PREC_NEG};
    }
    if (IS(n, "abs")) {
        if (ir_teq(a0->ty, T_INT)) return (Cx){DF(d, "llabs(%s)", num(d, a0, 0)), "long long", A_};
        return (Cx){DF(d, "fabs(%s)", num(d, a0, 0)), "double", A_};
    }
    if (IS(n, "enum_name")) return (Cx){DF(d, "[%s name]", obj(d, a0)), "NSString *", A_};
    if (IS(n, "enum_value")) return (Cx){DF(d, "[%s value]", obj(d, a0)), "long long", A_};
    if (IS(n, "floor") || IS(n, "ceil")) {
        if (ir_teq(a0->ty, T_INT)) return code(d, a0);
        return (Cx){DF(d, "mdc_%s(%s)", n, num(d, a0, 0)), "long long", A_};
    }
    if (IS(n, "sqrt") || IS(n, "log") || IS(n, "log10")) return (Cx){DF(d, "mdc_%s(%s)", n, num(d, a0, 0)), "double", A_};
    if (IS(n, "atan2")) {
        const char *y = num(d, a0, 0);
        return (Cx){DF(d, "atan2(%s, %s)", y, num(d, a->items[1], 0)), "double", A_};
    }
    if (dyn_is_math(n)) return (Cx){DF(d, "mdc_math(%s(%s))", n, num(d, a0, 0)), "double", A_};
    if (IS(n, "min") || IS(n, "max")) {
        if (a->count == 1) return (Cx){DF(d, "mdc_%s_of(%s)", n, obj(d, a0)), "id", A_};
        if (ir_teq(x->ty, T_INT) || ir_teq(x->ty, T_FLOAT)) {
            const char *fn = DF(d, "mdc_%s%s", ir_teq(x->ty, T_INT) ? "i" : "f", n);
            const char *out = num(d, a0, 0);
            for (size_t i = 1; i < a->count; ++i) out = DF(d, "%s(%s, %s)", fn, out, num(d, a->items[i], 0));
            return (Cx){out, ctype(d, x->ty), A_};
        }
        return (Cx){DF(d, "mdc_%s_of([MdcList of:@[%s]])", n, joined_objs(d, a)), "id", A_};
    }
    if (IS(n, "sum")) {
        if (ir_teq(x->ty, T_INT)) return (Cx){DF(d, "mdc_sum_int(%s)", obj(d, a0)), "long long", A_};
        return (Cx){DF(d, "mdc_sum_float(%s)", obj(d, a0)), "double", A_};
    }
    if (IS(n, "sorted_by")) {
        const char *rev = a->count > 2 ? num(d, a->items[2], 0) : "NO";
        const char *o = obj(d, a0);
        return (Cx){DF(d, "mdc_sorted_by(%s, %s, %s)", o, obj(d, a->items[1]), rev), "MdcList *", A_};
    }
    if (IS(n, "min_by") || IS(n, "max_by")) {
        const char *o = obj(d, a0);
        return (Cx){DF(d, "mdc_%s(%s, %s)", n, o, obj(d, a->items[1])), "id", A_};
    }
    if (IS(n, "sorted")) return (Cx){DF(d, "mdc_sorted(%s)", obj(d, a0)), "MdcList *", A_};
    if (IS(n, "round")) {
        if (a->count == 2) {
            const char *v = num(d, a0, 0);
            return (Cx){DF(d, "mdc_round_to(%s, %s)", v, num(d, a->items[1], 0)), "double", A_};
        }
        return (Cx){DF(d, "mdc_round_int(%s)", num(d, a0, 0)), "long long", A_};
    }
    if (IS(n, "some")) return code(d, a0);
    if (IS(n, "range")) {
        IrStrs nums = {0};
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&nums, num(d, a->items[i], 0));
        if (nums.count == 1) {
            const char *only = nums.items[0];
            nums.count = 0;
            md_vec_push(&nums, "0");
            md_vec_push(&nums, only);
        }
        if (nums.count == 2) md_vec_push(&nums, "1");
        Cx out = {DF(d, "mdc_range(%s)", kit_join(d->A, &nums, ", ")), "MdcList *", A_};
        md_vec_free(&nums);
        return out;
    }
    if (IS(n, "set")) {
        if (!a->count) return (Cx){"[MdcSet new]", "MdcSet *", A_};
        return (Cx){DF(d, "[MdcSet of:[%s snapshot]]", obj(d, a0)), "MdcSet *", A_};
    }
    if (IS(n, "set_items")) return (Cx){DF(d, "[%s asList]", obj(d, a0)), "MdcList *", A_};
    dyn_unimplemented(d, n);
}

static Cx bmethod(Dyn *d, const IrNode *x) {
    const char *n = x->name, *recv = x->recv;
    const char *o = obj(d, x->obj);
    const IrList *a = &x->args;
    const IrNode *a0 = a->count ? a->items[0] : NULL;
    if (IS(recv, "str")) {
        if (IS(n, "split")) return (Cx){DF(d, "mdc_str_split(%s, %s)", o, a0 ? obj(d, a0) : "nil"), "MdcList *", A_};
        if (IS(n, "join")) return (Cx){DF(d, "mdc_str_join(%s, %s)", o, obj(d, a0)), "NSString *", A_};
        const char *ret = IS(n, "find") || IS(n, "count") ? "long long" : IS(n, "startswith") || IS(n, "endswith") ? "BOOL"
                                                                                                                 : "NSString *";
        IrStrs args = {0};
        md_vec_push(&args, o);
        for (size_t i = 0; i < a->count; ++i) md_vec_push(&args, obj(d, a->items[i]));
        Cx out = {DF(d, "mdc_str_%s(%s)", n, kit_join(d->A, &args, ", ")), ret, A_};
        md_vec_free(&args);
        return out;
    }
    if (IS(recv, "list")) {
        if (IS(n, "append")) return (Cx){DF(d, "[%s append:%s]", o, obj(d, a0)), "void", A_};
        if (IS(n, "extend")) return (Cx){DF(d, "[%s extend:%s]", o, obj(d, a0)), "void", A_};
        if (IS(n, "insert")) {
            const char *i = num(d, a0, 0);
            return (Cx){DF(d, "[%s insert:%s value:%s]", o, i, obj(d, a->items[1])), "void", A_};
        }
        if (IS(n, "pop")) return (Cx){a0 ? DF(d, "[%s pop:%s]", o, num(d, a0, 0)) : DF(d, "[%s pop]", o), "id", A_};
        if (IS(n, "index") || IS(n, "count")) return (Cx){DF(d, "[%s %s:%s]", o, n, obj(d, a0)), "long long", A_};
        if (IS(n, "remove")) return (Cx){DF(d, "[%s remove:%s]", o, obj(d, a0)), "void", A_};
        if (IS(n, "clear") || IS(n, "reverse") || IS(n, "sort")) return (Cx){DF(d, "[%s %s]", o, n), "void", A_};
        if (IS(n, "sort_by")) {
            const char *rev = a->count > 1 ? num(d, a->items[1], 0) : "NO";
            return (Cx){DF(d, "[%s sortBy:%s reverse:%s]", o, obj(d, a0), rev), "void", A_};
        }
    }
    if (IS(recv, "dict")) {
        if (IS(n, "get")) {
            const char *dflt = a->count > 1 ? obj(d, a->items[1]) : "MdcNone";
            return (Cx){DF(d, "[%s get:%s default:%s]", o, obj(d, a0), dflt), "id", A_};
        }
        if (IS(n, "pop")) return (Cx){DF(d, "[%s popKey:%s]", o, obj(d, a0)), "id", A_};
        if (IS(n, "keys") || IS(n, "values")) return (Cx){DF(d, "[%s %s]", o, n), "MdcList *", A_};
        if (IS(n, "clear")) return (Cx){DF(d, "[%s clear]", o), "void", A_};
    }
    if (IS(recv, "set")) {
        if (IS(n, "issubset") || IS(n, "issuperset") || IS(n, "isdisjoint"))
            return (Cx){DF(d, "[%s %s:%s]", o, n, obj(d, a0)), "BOOL", A_};
        if (IS(n, "union") || IS(n, "intersection") || IS(n, "difference"))
            return (Cx){DF(d, "[%s %s:%s]", o, IS(n, "union") ? "union_" : n, obj(d, a0)), "MdcSet *", A_};
        if (IS(n, "clear")) return (Cx){DF(d, "[%s clear]", o), "void", A_};
        return (Cx){DF(d, "[%s %s:%s]", o, n, obj(d, a0)), "void", A_};
    }
    if (IS(n, "sort_by")) {
        const char *rev = a->count > 1 ? num(d, a->items[1], 0) : "NO";
        return (Cx){DF(d, "[%s sortBy:%s reverse:%s]", o, obj(d, a0), rev), "void", A_};
    }
    dyn_unimplemented(d, DF(d, "%s.%s", recv, n));
}

/* (code, its C type, precedence): x in its natural form. */
static Cx code(Dyn *d, const IrNode *x) {
    switch (x->k) {
    case IR_CONST:
        switch (x->cv) {
        case CV_NONE: return (Cx){"MdcNone", "id", A_};
        case CV_BOOL: return (Cx){x->b ? "YES" : "NO", "BOOL", A_};
        case CV_INT: {
            int64_t v = x->i;
            if (v == INT64_MIN) return (Cx){"INT64_MIN", "long long", A_};
            uint64_t mag = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
            return (Cx){DF(d, "%lld%s", (long long)v, mag > ((uint64_t)1 << 31) ? "LL" : ""), "long long", v >= 0 ? A_ : PREC_NEG};
        }
        case CV_FLOAT: {
            const char *lit = isinf(x->f) ? (x->f > 0 ? "INFINITY" : "-INFINITY") : isnan(x->f) ? "NAN" : kit_repr_float(d->A, x->f);
            return (Cx){lit, "double", lit[0] != '-' ? A_ : PREC_NEG};
        }
        case CV_STR: return (Cx){objc_str(d, x->s), "NSString *", A_};
        }
        break;
    case IR_NAME: {
        if (IS(x->kind, "self"))
            return (Cx){"self", OC(d)->cls_now ? DF(d, "%s *", cname(d, OC(d)->cls_now->name)) : "id", A_};
        if (IS(x->kind, "const")) {
            const IrConst *k = md_map_get(&d->m->consts, x->id);
            return (Cx){ident(d, x->id), ctype(d, k->type), A_};
        }
        const Slot *found = lookup(d, x->id);
        if (!found) return (Cx){ident(d, x->id), ctype(d, x->ty), A_};
        return (Cx){found->cn, found->ct, A_};
    }
    case IR_FIELDGET: {
        const IrField *f = x->owner && md_map_has(&d->m->classes, x->owner) ? field_decl(d, x->owner, x->name) : NULL;
        const char *ct = f ? ctype(d, f->type) : ctype(d, x->ty);
        Cx o = code(d, x->obj);
        const char *p = prop(d, x->name);
        if (md_ends_with(o.ct, "*") && !IS(o.ct, "id") && !starts(o.ct, "id<"))
            return (Cx){DF(d, "%s.%s", paren(d, o.s, o.p, A_), p), ct, A_};
        return (Cx){DF(d, "[%s %s]", o.s, p), ct, A_};
    }
    case IR_ENUMMEMBER: {
        const char *n = cname(d, x->enum_);
        return (Cx){DF(d, "%s.%s", n, member_name(d, x->member)), DF(d, "%s *", n), A_};
    }
    case IR_NEW: {
        IrFields order = {0};
        dyn_ctor_order(d, x->cls, &order);
        IrList nargs = {0};
        dyn_new_args(d, x, &nargs);
        IrStrs args = {0};
        for (size_t i = 0; i < nargs.count && i < order.count; ++i)
            md_vec_push(&args, conv(d, nargs.items[i], ctype(d, order.items[i]->type)));
        const char *n = cname(d, x->cls);
        Cx out = !order.count ? (Cx){DF(d, "[%s new]", n), DF(d, "%s *", n), A_}
                              : (Cx){init_call(d, x->cls, &args, DF(d, "[%s alloc]", n)), DF(d, "%s *", n), A_};
        md_vec_free(&order);
        md_vec_free(&nargs);
        md_vec_free(&args);
        return out;
    }
    case IR_CALL: {
        const IrFunc *f = md_map_get(&d->m->funcs, x->func);
        IrStrs ps = sig_params(d, f);
        IrStrs args = call_args(d, &ps, &x->args);
        Cx out = {DF(d, "%s(%s)", ident(d, x->func), kit_join(d->A, &args, ", ")), sig_ret(d, f), A_};
        md_vec_free(&ps);
        md_vec_free(&args);
        return out;
    }
    case IR_METHODCALL: return method_call(d, x);
    case IR_STATICCALL: {
        const IrClass *c = md_map_get(&d->m->classes, x->cls);
        const IrFunc *f = md_map_get(&c->methods, x->method);
        IrStrs ps = sig_params(d, f);
        IrStrs args = call_args(d, &ps, &x->args);
        Cx out = {send(d, cname(d, x->cls), f, &args), sig_ret(d, f), A_};
        md_vec_free(&ps);
        md_vec_free(&args);
        return out;
    }
    case IR_SUPERCALL: {
        const IrFunc *f = method_decl(d, x->base, x->method);
        IrStrs ps = sig_params(d, f);
        IrStrs args = call_args(d, &ps, &x->args);
        Cx out = {send(d, "super", f, &args), sig_ret(d, f), A_};
        md_vec_free(&ps);
        md_vec_free(&args);
        return out;
    }
    case IR_BUILTIN: return builtin(d, x);
    case IR_BUILTINMETHOD: return bmethod(d, x);
    case IR_BINOP: return binop_code(d, x);
    case IR_COMPARE: return compare_code(d, x);
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, num(d, x->values.items[i], p + 1));
        Cx out = {kit_join(d->A, &parts, IS(x->op, "and") ? " && " : " || "), "BOOL", p};
        md_vec_free(&parts);
        return out;
    }
    case IR_NOT: return (Cx){DF(d, "!%s", num(d, x->operand, A_)), "BOOL", PREC_NOT};
    case IR_NEG: return (Cx){DF(d, "-%s", num(d, x->operand, PREC_NEG + 1)), ctype(d, x->ty), PREC_NEG};
    case IR_ISNONE: return (Cx){DF(d, "%s %s MdcNone", obj(d, x->operand), x->negate ? "!=" : "=="), "BOOL", PREC_CMP};
    case IR_IFEXP: {
        const char *ct = ctype(d, x->ty);
        const char *c = num(d, x->cond, 1);
        if (prim(ct)) {
            const char *a = num(d, x->then_x, 1);
            return (Cx){DF(d, "%s ? %s : %s", c, a, num(d, x->else_x, 1)), ct, 0};
        }
        const char *a = obj(d, x->then_x);
        return (Cx){DF(d, "%s ? %s : %s", c, a, obj(d, x->else_x)), ct, 0};
    }
    case IR_INDEX: {
        const char *o = obj(d, x->obj);
        if (IS(x->recv, "str")) return (Cx){DF(d, "mdc_char_at(%s, %s)", o, num(d, x->index, 0)), "NSString *", A_};
        if (IS(x->recv, "dict")) return (Cx){DF(d, "[%s item:%s]", o, obj(d, x->index)), "id", A_};
        return (Cx){DF(d, "[%s at:%s]", o, num(d, x->index, 0)), "id", A_};
    }
    case IR_SLICE: {
        const char *lo = !x->lo ? "nil" : DF(d, "@(%s)", num(d, x->lo, 0));
        const char *hi = !x->hi ? "nil" : DF(d, "@(%s)", num(d, x->hi, 0));
        if (IS(x->recv, "str")) return (Cx){DF(d, "mdc_slice_str(%s, %s, %s)", obj(d, x->obj), lo, hi), "NSString *", A_};
        return (Cx){DF(d, "[%s slice:%s to:%s]", obj(d, x->obj), lo, hi), "MdcList *", A_};
    }
    case IR_LISTLIT:
        if (!x->elems.count) return (Cx){"[MdcList new]", "MdcList *", A_};
        return (Cx){DF(d, "[MdcList of:@[%s]]", joined_objs(d, &x->elems)), "MdcList *", A_};
    case IR_SETLIT:
        if (!x->elems.count) return (Cx){"[MdcSet new]", "MdcSet *", A_};
        return (Cx){DF(d, "[MdcSet of:@[%s]]", joined_objs(d, &x->elems)), "MdcSet *", A_};
    case IR_DICTLIT: {
        if (!x->keys.count) return (Cx){"[MdcDict new]", "MdcDict *", A_};
        IrStrs kv = {0};
        for (size_t i = 0; i < x->keys.count && i < x->values.count; ++i) {
            const char *k = obj(d, x->keys.items[i]);
            md_vec_push(&kv, DF(d, "%s, %s", k, obj(d, x->values.items[i])));
        }
        Cx out = {DF(d, "[MdcDict of:@[%s]]", kit_join(d->A, &kv, ", ")), "MdcDict *", A_};
        md_vec_free(&kv);
        return out;
    }
    case IR_FSTRING: return (Cx){fstring(d, &x->parts), "NSString *", A_};
    case IR_UNWRAP: return code(d, x->operand);
    case IR_UPCAST: {
        Cx c = code(d, x->operand);
        return (Cx){c.s, prim(c.ct) ? ctype(d, x->ty) : c.ct, c.p};
    }
    case IR_LISTCOMP: return (Cx){listcomp(d, x), "MdcList *", A_};
    case IR_LAMBDA: return (Cx){lambda_code(d, x), ctype(d, x->ty), A_};
    case IR_CALLVALUE: {
        Cx f = code(d, x->callee);
        const char *fs = simple(f.s) ? f.s : DF(d, "(%s)", f.s);
        return (Cx){DF(d, "%s(%s)", fs, joined_objs(d, &x->args)), "id", A_};
    }
    case IR_ERRORMESSAGE: {
        const Slot *found = lookup(d, x->var);
        return (Cx){DF(d, "%s.message", found ? found->cn : ident(d, x->var)), "NSString *", A_};
    }
    case IR_COPYOF: return (Cx){DF(d, "mdc_copy(%s)", obj(d, x->operand)), ctype(d, x->ty), A_};
    default: break;
    }
    dyn_unimplemented(d, "expression");
}

/* ------------------------------------------------------------------------------------------------ statements */

static void stmt(Dyn *d, const IrNode *s);

static void block(Dyn *d, const IrList *stmts) {
    IrList flat = {0};
    kit_lower_unpack(stmts, &flat);
    for (size_t i = 0; i < flat.count; ++i) {
        if (flat.items[i]->k == IR_MATCH) {
            IrList lowered = {0};
            kit_lower_match(d->A, flat.items[i], &lowered);
            block(d, &lowered);
            md_vec_free(&lowered);
        } else {
            stmt(d, flat.items[i]);
        }
    }
    md_vec_free(&flat);
}

/* `{ ... }` contents: a new scope. */
static void scoped(Dyn *d, const IrList *stmts, const char *bind_name) {
    push(d);
    kw_in(d->w);
    if (bind_name) declare(d, bind_name, "MdcError *");
    block(d, stmts);
    kw_out(d->w);
    pop(d);
}

/* (code, C type) of an assignable name or field; false if it is neither. */
static bool place(Dyn *d, const IrNode *t, const char **pc, const char **pct) {
    if (t->k == IR_NAME && !IS(t->kind, "self") && !IS(t->kind, "const")) {
        const Slot *s = lookup(d, t->id);
        if (!s) return false;
        *pc = s->cn;
        *pct = s->ct;
        return true;
    }
    if (t->k == IR_NAME && IS(t->kind, "const")) {
        const IrConst *k = md_map_get(&d->m->consts, t->id);
        *pc = ident(d, t->id);
        *pct = ctype(d, k->type);
        return true;
    }
    if (t->k == IR_FIELDGET) {
        const IrField *f = field_decl(d, t->owner, t->name);
        if (!f) {
            const char *cls = t->obj->ty->kind == TY_NAMED ? t->obj->ty->name : t->owner;
            f = md_map_has(&d->m->classes, cls) ? field_decl(d, cls, t->name) : NULL;
        }
        const char *ct = f ? ctype(d, f->type) : "id";
        Cx o = code(d, t->obj);
        if (IS(o.ct, "id") && t->obj->ty->kind == TY_NAMED) {   /* a list or dict item: dot syntax needs the class */
            o.s = DF(d, "((%s)%s)", ctype(d, t->obj->ty), o.s);
            o.p = A_;
        }
        *pc = DF(d, "%s.%s", paren(d, o.s, o.p, A_), prop(d, t->name));
        *pct = ct;
        return true;
    }
    return false;
}

static void assign(Dyn *d, const IrNode *target, const IrNode *value) {
    if (target->k == IR_INDEX) {
        const char *o = obj(d, target->obj);
        if (IS(target->recv, "dict")) {
            const char *k = obj(d, target->index);
            DW(d, DF(d, "[%s put:%s value:%s];", o, k, obj(d, value)));
        } else {
            const char *i = num(d, target->index, 0);
            DW(d, DF(d, "[%s set:%s to:%s];", o, i, obj(d, value)));
        }
        return;
    }
    const char *pc, *pct;
    if (!place(d, target, &pc, &pct)) dyn_unimplemented(d, "assignment target");
    DW(d, DF(d, "%s = %s;", pc, conv(d, value, pct)));
}

static void for_range(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    int64_t k = s->has_step_const ? s->step_const : 0;
    if (!k) {
        const char *a = num(d, s->start, 0);
        const char *b = num(d, s->stop, 0);
        const char *it = DF(d, "mdc_range(%s, %s, %s).items", a, b, num(d, s->step, 0));
        DW(d, DF(d, "for (NSNumber *%s_ in %s) {", ident(d, s->var), it));
        push(d);
        const char *cn = declare(d, s->var, "long long");
        kw_in(w);
        DW(d, DF(d, "long long %s = %s_.longLongValue;", cn, cn));
        block(d, &s->body);
        kw_out(w);
        pop(d);
        DW(d, "}");
        return;
    }
    push(d);
    const Slot *existing = lookup(d, s->var);
    const char *start = num(d, s->start, 0);
    const IrNode *stop = s->stop;
    const char *end, *init_extra;
    if (stop->k == IR_CONST || (stop->k == IR_NAME && !IS(stop->kind, "self") && !assigns(&s->body, stop->id))) {
        end = num(d, stop, PREC_CMP + 1);
        init_extra = "";
    } else {
        end = DF(d, "%s_end", existing ? existing->cn : ident(d, s->var));
        init_extra = DF(d, ", %s = %s", end, num(d, stop, 0));
    }
    /* a new value given to the variable in the body lasts until the next step: then the loop counts in a hidden
     * variable and copies it into the variable at the top of the body */
    bool hidden = kit_range_hidden(s);
    bool reuse = existing && IS(existing->ct, "long long");
    const char *cn, *init, *counter;
    if (reuse) {
        cn = existing->cn;
        counter = hidden ? DF(d, "mdc_%s", cn) : cn;
        if (*init_extra && !hidden) {
            DW(d, DF(d, "long long %s = %s;", end, num(d, stop, 0)));
            init_extra = "";
        }
        init = hidden ? DF(d, "long long %s = %s%s", counter, start, init_extra) : DF(d, "%s = %s", cn, start);
    } else {
        cn = declare(d, s->var, "long long");
        counter = hidden ? DF(d, "mdc_%s", cn) : cn;
        init = DF(d, "long long %s = %s%s", counter, start, init_extra);
    }
    const char *step = k == 1 ? DF(d, "%s++", counter) : k == -1 ? DF(d, "%s--", counter)
                     : k > 0 ? DF(d, "%s += %lld", counter, (long long)k) : DF(d, "%s -= %lld", counter, (long long)-k);
    /* a step that could pass the end of long long, where it would wrap around, is guarded */
    if (kit_range_wraps(s))
        step = k > 0 ? DF(d, "%s = %s > LLONG_MAX - %lld ? %s : %s + %lld", counter, counter, (long long)k, end, counter,
                          (long long)k)
                     : DF(d, "%s = %s < LLONG_MIN + %lld ? %s : %s - %lld", counter, counter, (long long)-k, end, counter,
                          (long long)-k);
    DW(d, DF(d, "for (%s; %s %s %s; %s) {", init, counter, k > 0 ? "<" : ">", end, step));
    kw_in(w);
    if (hidden) DW(d, DF(d, reuse ? "%s = %s;" : "long long %s = %s;", cn, counter));
    block(d, &s->body);
    kw_out(w);
    pop(d);
    DW(d, "}");
}

static void for_each(Dyn *d, const IrNode *s) {
    KWriter *w = d->w;
    const char *it = obj(d, s->iter);
    const IrType *t0 = s->var_types.count > 0 ? s->var_types.items[0] : NULL;
    const IrType *t1 = s->var_types.count > 1 ? s->var_types.items[1] : NULL;
    push(d);
    if (IS(s->kind, "items")) {
        const char *kt = t0 ? boxed_ctype(d, t0) : "id";
        const char *vt = t1 ? ctype(d, t1) : "id";
        const char *dv = simple(it) ? it : NULL;
        if (!dv) {
            dv = "d_";
            DW(d, DF(d, "MdcDict *%s = %s;", dv, it));
        }
        const char *k = declare(d, s->vars.items[0], kt);
        DW(d, DF(d, "for (%s in %s.keysSnapshot) {", decl(d, kt, k), dv));
        kw_in(w);
        const char *v = declare(d, s->vars.items[1], vt);
        DW(d, DF(d, "%s = %s;", decl(d, vt, v), unbox_code(d, DF(d, "[%s item:%s]", dv, k), vt, t1)));
        block(d, &s->body);
        kw_out(w);
    } else {
        const char *vt = t0 ? boxed_ctype(d, t0) : "id";
        const char *src = IS(s->kind, "str") ? DF(d, "mdc_chars(%s).items", it)
                        : IS(s->kind, "keys") ? DF(d, "[%s keysSnapshot]", it)
                        : IS(s->kind, "values") ? DF(d, "[%s valuesSnapshot]", it)
                        : simple(it) ? DF(d, "%s.snapshot", it) : DF(d, "[%s snapshot]", it);
        const char *v = declare(d, s->vars.items[0], vt);
        DW(d, DF(d, "for (%s in %s) {", decl(d, vt, v), src));
        kw_in(w);
        block(d, &s->body);
        kw_out(w);
    }
    pop(d);
    DW(d, "}");
}

static IrNode *binop_node(Dyn *d, const IrNode *s) {
    IrNode *b = ir_node(d->A, IR_BINOP, s->line, s->target->ty);
    b->op = s->op;
    b->left = s->target;
    b->right = s->value;
    return b;
}

static void stmt(Dyn *d, const IrNode *s) {
    switch (s->k) {
    case IR_VARDECL: {
        const char *ct = ctype(d, s->vtype);
        const char *value = conv(d, s->value, ct);
        const Slot *here = md_map_get(&md_vec_last(&OC(d)->scopes), s->name);
        if (lookup(d, s->name) && here) {
            DW(d, DF(d, "%s = %s;", here->cn, value));
        } else {
            const char *cn = declare(d, s->name, ct);
            DW(d, DF(d, "%s = %s;", decl(d, ct, cn), value));
        }
        break;
    }
    case IR_ASSIGN: assign(d, s->target, s->value); break;
    case IR_AUGASSIGN: {
        const IrNode *t = s->target;
        if (t->ty->kind == TY_LIST && IS(s->op, "+")) {
            const char *a = obj(d, t);
            DW(d, DF(d, "[%s extend:%s];", a, obj(d, s->value)));
            return;
        }
        const char *pc, *pct;
        if (place(d, t, &pc, &pct) && prim(pct) && (IS(s->op, "+") || IS(s->op, "-") || IS(s->op, "*")) &&
            (ir_teq(t->ty, T_INT) || ir_teq(t->ty, T_FLOAT))) {
            DW(d, DF(d, "%s %s= %s;", pc, s->op, num(d, s->value, 0)));
            return;
        }
        assign(d, t, binop_node(d, s));
        break;
    }
    case IR_EXPRSTMT: DW(d, DF(d, "%s;", code(d, s->expr).s)); break;
    case IR_IF: {
        DW(d, DF(d, "if (%s) {", cond(d, s->cond)));
        scoped(d, &s->then, NULL);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            DW(d, DF(d, "} else if (%s) {", cond(d, rest->items[0]->cond)));
            scoped(d, &rest->items[0]->then, NULL);
            rest = &rest->items[0]->orelse;
        }
        if (rest->count) {
            DW(d, "} else {");
            scoped(d, rest, NULL);
        }
        DW(d, "}");
        break;
    }
    case IR_WHILE:
        DW(d, DF(d, "while (%s) {", cond(d, s->cond)));
        scoped(d, &s->body, NULL);
        DW(d, "}");
        break;
    case IR_FORRANGE: for_range(d, s); break;
    case IR_FOREACH: for_each(d, s); break;
    case IR_BREAK: DW(d, "break;"); break;
    case IR_CONTINUE: DW(d, "continue;"); break;
    case IR_RETURN:
        if (!s->value || IS(OC(d)->ret, "void")) DW(d, "return;");
        else DW(d, DF(d, "return %s;", conv(d, s->value, OC(d)->ret)));
        break;
    case IR_ASSERT: {
        const char *msg = s->msg ? DF(d, "[@\"assertion failed: \" stringByAppendingString:%s]", obj(d, s->msg))
                                 : objc_str(d, "assertion failed");
        DW(d, DF(d, "if (!(%s)) mdc_panic(%s);", cond(d, s->cond), msg));
        break;
    }
    case IR_RAISE: DW(d, DF(d, "@throw [MdcError withMessage:%s];", obj(d, s->msg))); break;
    case IR_TRY: {
        DW(d, "@try {");
        scoped(d, &s->body, NULL);
        const char *v = !s->var || IS(s->var, "_") ? "_v" : ident(d, s->var);
        DW(d, DF(d, "} @catch (MdcError *%s) {", v));
        scoped(d, &s->handler, s->var);
        DW(d, "}");
        break;
    }
    default: dyn_unimplemented(d, "statement");
    }
}

/* ------------------------------------------------------------------------------------------------ declarations */

static void doc(Dyn *d, const char *text) { dyn_doc(d, text, "///"); }

static IrStrs param_names(Dyn *d, const IrFunc *f) {
    IrStrs out = {0};
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&out, IS(f->params.items[i]->name, "_") ? "_v" : ident(d, f->params.items[i]->name));
    return out;
}

static const char *init_params(Dyn *d, const char *cn) {
    IrFields order = {0};
    dyn_ctor_order(d, cn, &order);
    const char *head = init_head(d, &order);
    IrStrs parts = {0};
    for (size_t i = 0; i < order.count; ++i)
        md_vec_push(&parts, DF(d, "%s:(%s)%s", i == 0 ? head : prop(d, order.items[i]->name), ctype(d, order.items[i]->type),
                               ident(d, order.items[i]->name)));
    const char *s = kit_join(d->A, &parts, " ");
    md_vec_free(&parts);
    md_vec_free(&order);
    return s;
}

static const char *func_sig(Dyn *d, const IrFunc *f) {
    IrStrs ps = sig_params(d, f);
    IrStrs parts = {0};
    for (size_t i = 0; i < f->params.count; ++i)
        md_vec_push(&parts, decl(d, ps.items[i], IS(f->params.items[i]->name, "_") ? "_v" : ident(d, f->params.items[i]->name)));
    const char *s = DF(d, "static %s(%s)", decl(d, sig_ret(d, f), ident(d, f->name)), parts.count ? kit_join(d->A, &parts, ", ") : "void");
    md_vec_free(&ps);
    md_vec_free(&parts);
    return s;
}

/* A function body, with its parameters in scope. */
static void body(Dyn *d, const IrList *stmts, const IrStrs *names, const IrStrs *cts, const char *ret) {
    const char *saved = OC(d)->ret;
    OC(d)->ret = ret;
    push(d);
    for (size_t i = 0; i < names->count; ++i) declare(d, names->items[i], cts->items[i]);
    kw_in(d->w);
    block(d, stmts);
    if (!IS(ret, "void") && !ends(d, stmts)) DW(d, "mdc_panic(@\"unreachable: the function ended without return\");");
    kw_out(d->w);
    pop(d);
    OC(d)->ret = saved;
}

static void function(Dyn *d, const IrFunc *f) {
    doc(d, f->doc);
    IrStrs ps = sig_params(d, f);
    DW(d, DF(d, "%s {  // %s:%d", func_sig(d, f), d->spec, f->line));
    IrStrs names = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&names, f->params.items[i]->name);
    body(d, &f->body, &names, &ps, sig_ret(d, f));
    DW(d, "}");
    kw_empty(d->w);
    md_vec_free(&ps);
    md_vec_free(&names);
}

static void enum_(Dyn *d, const IrEnum *e) {
    const char *n = cname(d, e->name);
    doc(d, e->doc);
    DW(d, DF(d, "@interface %s : MdcEnum", n));
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "@property (class, nonatomic, readonly) %s *%s;", n, member_name(d, e->members.items[i].name)));
    DW(d, "@end");
    kw_empty(d->w);
    DW(d, DF(d, "@implementation %s", n));
    IrStrs names = {0}, values = {0};
    for (size_t i = 0; i < e->members.count; ++i) {
        md_vec_push(&names, objc_str(d, e->members.items[i].name));
        md_vec_push(&values, DF(d, "@(%lld)", (long long)e->members.items[i].value));
    }
    DW(d, DF(d, "+ (NSArray<NSString *> *)mdcNames { return @[%s]; }", kit_join(d->A, &names, ", ")));
    DW(d, DF(d, "+ (NSArray<NSNumber *> *)mdcValues { return @[%s]; }", kit_join(d->A, &values, ", ")));
    md_vec_free(&names);
    md_vec_free(&values);
    for (size_t i = 0; i < e->members.count; ++i)
        DW(d, DF(d, "+ (%s *)%s { return [self member:%zu]; }", n, member_name(d, e->members.items[i].name), i));
    if (!IS(n, e->name))
        DW(d, DF(d, "- (NSString *)description { return [@\"%s.\" stringByAppendingString:self.name]; }", e->name));
    DW(d, "@end");
    kw_empty(d->w);
}

static void interface(Dyn *d, const IrClass *c) {
    const char *n = cname(d, c->name);
    doc(d, c->doc);
    if (ir_is_interface(c)) {
        IrStrs ext = {0};
        md_vec_push(&ext, "NSObject");
        for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&ext, cname(d, c->interfaces.items[i]->name));
        DW(d, DF(d, "@protocol %s <%s>", n, kit_join(d->A, &ext, ", ")));
        md_vec_free(&ext);
        md_map_each(&c->methods, me) {
            const IrFunc *f = me->value;
            IrStrs names = param_names(d, f);
            DW(d, DF(d, "- %s;", selector_decl(d, f, f, &names)));
            md_vec_free(&names);
        }
        DW(d, "@end");
        kw_empty(d->w);
        return;
    }
    const char *base = c->base ? cname(d, c->base->name) : "NSObject";
    IrStrs protos = {0};
    for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&protos, cname(d, c->interfaces.items[i]->name));
    if (c->is_tuple) md_vec_push(&protos, "MdcTuple");
    DW(d, DF(d, "@interface %s : %s%s", n, base, protos.count ? DF(d, " <%s>", kit_join(d->A, &protos, ", ")) : ""));
    md_vec_free(&protos);
    for (size_t i = 0; i < c->fields.count; ++i) {
        const char *ct = ctype(d, c->fields.items[i]->type);
        const char *attrs = prim(ct) ? "nonatomic" : starts(ct, "MdcF") ? "nonatomic, copy" : "nonatomic, strong";
        DW(d, DF(d, "@property (%s) %s;", attrs, decl(d, ct, prop(d, c->fields.items[i]->name))));
    }
    IrFields order = {0};
    dyn_ctor_order(d, c->name, &order);
    if (order.count) DW(d, DF(d, "- (instancetype)%s;", init_params(d, c->name)));
    md_vec_free(&order);
    md_map_each(&c->methods, me) {
        const IrFunc *f = me->value;
        if (IS(f->name, "__str__")) continue;
        const IrFunc *root = f->static_ ? f : root_decl(d, c->name, f);
        IrStrs names = param_names(d, f);
        DW(d, DF(d, "%s %s;", f->static_ ? "+" : "-", selector_decl(d, f, root, &names)));
        md_vec_free(&names);
    }
    DW(d, "@end");
    kw_empty(d->w);
}

static const char *rule_cond(Dyn *d, const IrField *f, const char *kind) {
    const char *v = DF(d, "_%s", prop(d, f->name));
    if (IS(kind, "required")) return DF(d, "%s.length == 0", v);
    if (IS(kind, "lo") || IS(kind, "hi")) {
        bool lo = IS(kind, "lo");
        double bound = lo ? f->lo : f->hi;
        bool strict = lo ? f->lo_strict : f->hi_strict;
        const char *op = lo ? (strict ? "<=" : "<") : (strict ? ">=" : ">");
        const char *b = ir_teq(f->type, T_INT) && bound == (double)(long long)bound ? DF(d, "%lld", (long long)bound)
                                                                                  : kit_repr_float(d->A, bound);
        return DF(d, "%s %s %s", v, op, b);
    }
    IrStrs parts = {0};
    for (size_t i = 0; i < f->one_of.count; ++i)
        md_vec_push(&parts, DF(d, "![%s isEqualToString:%s]", v, objc_str(d, f->one_of.items[i])));
    const char *s = kit_join(d->A, &parts, " && ");
    md_vec_free(&parts);
    return s;
}

static void method(Dyn *d, const IrClass *c, const IrFunc *f) {
    doc(d, f->doc);
    const IrFunc *root = f->static_ ? f : root_decl(d, c->name, f);
    IrStrs ps = sig_params(d, root);
    const char *r = sig_ret(d, root);
    IrStrs names = param_names(d, f);
    const char *head;
    if (IS(f->name, "__str__")) {
        head = "- (NSString *)description";
        r = "NSString *";
    } else {
        head = DF(d, "%s %s", f->static_ ? "+" : "-", selector_decl(d, f, root, &names));
    }
    if (f->abstract) {
        DW(d, DF(d, "%s { mdc_panic(@\"%s.%s is abstract\"); }", head, c->name, f->name));
        kw_empty(d->w);
    } else {
        DW(d, DF(d, "%s {  // %s:%d", head, d->spec, f->line));
        IrStrs pn = {0}, pt = {0};
        if (!f->static_) {
            md_vec_push(&pn, "self");
            md_vec_push(&pt, DF(d, "%s *", cname(d, c->name)));
        }
        for (size_t i = 0; i < f->params.count && i < ps.count; ++i) {
            md_vec_push(&pn, f->params.items[i]->name);
            md_vec_push(&pt, ps.items[i]);
        }
        body(d, &f->body, &pn, &pt, r);
        DW(d, "}");
        kw_empty(d->w);
        md_vec_free(&pn);
        md_vec_free(&pt);
    }
    md_vec_free(&ps);
    md_vec_free(&names);
}

static void implementation(Dyn *d, const IrClass *c) {
    if (ir_is_interface(c)) return;
    MdArena *A = d->A;
    const char *n = cname(d, c->name);
    OC(d)->cls_now = c;
    DW(d, DF(d, "@implementation %s", n));
    kw_empty(d->w);
    IrFields order = {0};
    dyn_ctor_order(d, c->name, &order);
    KitRules rules = {0};
    kit_rule_checks(A, c, &rules);
    if (order.count || rules.count || c->post_init) {
        DW(d, DF(d, "- (instancetype)%s {  // %s:%d", order.count ? init_params(d, c->name) : "init", d->spec, c->line));
        kw_in(d->w);
        const char *sup;
        if (c->base) {
            IrFields base_order = {0};
            dyn_ctor_order(d, c->base->name, &base_order);
            IrStrs base_args = {0};
            for (size_t i = 0; i < base_order.count; ++i) md_vec_push(&base_args, ident(d, base_order.items[i]->name));
            sup = init_call(d, c->base->name, &base_args, "super");
            md_vec_free(&base_args);
            md_vec_free(&base_order);
        } else {
            sup = "[super init]";
        }
        DW(d, DF(d, "if ((self = %s)) {", sup));
        kw_in(d->w);
        for (size_t i = 0; i < c->fields.count; ++i)
            DW(d, DF(d, "_%s = %s;", prop(d, c->fields.items[i]->name), ident(d, c->fields.items[i]->name)));
        push(d);
        declare(d, "self", DF(d, "%s *", n));
        IrFields all = {0};
        ir_all_fields(d->m, c->name, &all);
        for (size_t i = 0; i < all.count; ++i) declare(d, all.items[i]->name, ctype(d, all.items[i]->type));
        md_vec_free(&all);
        for (size_t i = 0; i < rules.count; ++i)
            DW(d, DF(d, "if (%s) @throw [MdcError withMessage:%s];", rule_cond(d, rules.items[i].field, rules.items[i].kind),
                     objc_str(d, rules.items[i].message)));
        if (c->post_init) block(d, &c->post_init->body);
        pop(d);
        kw_out(d->w);
        DW(d, "}");
        DW(d, "return self;");
        kw_out(d->w);
        DW(d, "}");
        kw_empty(d->w);
    }
    md_vec_free(&rules);
    md_vec_free(&order);
    md_map_each(&c->methods, me) method(d, c, me->value);
    IrFields fields = {0};
    ir_all_fields(d->m, c->name, &fields);
    if (!dyn_has_str(d, c->name)) {
        IrStrs fparts = {0};
        MdBuf args = {0};
        for (size_t i = 0; i < fields.count; ++i) {
            md_vec_push(&fparts, DF(d, "%s%%@", fmt_text(d, DF(d, "%s=", fields.items[i]->name))));
            md_buf_printf(&args, ", mdc_repr(%s)",
                          box_code(d, DF(d, "self.%s", prop(d, fields.items[i]->name)), ctype(d, fields.items[i]->type)));
        }
        const char *fmt = DF(d, "%s%s)", fmt_text(d, DF(d, "%s(", c->name)), kit_join(A, &fparts, ", "));
        DW(d, DF(d, "- (NSString *)description { return [NSString stringWithFormat:@\"%s\"%s]; }", fmt,
                 args.data ? md_buf_take(&args, A) : ""));
        md_buf_free(&args);
        md_vec_free(&fparts);
        kw_empty(d->w);
    }
    if (ir_is_record(c) && !md_map_has(&c->methods, "__eq__")) {
        IrStrs conds = {0}, hashes = {0};
        long long pw = 1;
        for (size_t i = 0; i < fields.count; ++i) {
            const char *ct = ctype(d, fields.items[i]->type);
            const char *pn = prop(d, fields.items[i]->name);
            md_vec_push(&conds, DF(d, "mdc_eq(%s, %s)", box_code(d, DF(d, "self.%s", pn), ct), box_code(d, DF(d, "o.%s", pn), ct)));
            md_vec_push(&hashes, DF(d, "[%s hash] * %lld", box_code(d, DF(d, "self.%s", pn), ct), pw));
            pw = pw * 31 % 1000003;
        }
        DW(d, "- (BOOL)isEqual:(id)other {");
        kw_in(d->w);
        DW(d, DF(d, "if (![other isKindOfClass:[%s class]]) return NO;", n));
        DW(d, DF(d, "%s *o = other;", n));
        DW(d, DF(d, "return %s;", conds.count ? kit_join(A, &conds, " && ") : "YES"));
        kw_out(d->w);
        DW(d, "}");
        kw_empty(d->w);
        DW(d, DF(d, "- (NSUInteger)hash { return %s; }", hashes.count ? kit_join(A, &hashes, " ^ ") : "0"));
        kw_empty(d->w);
        md_vec_free(&conds);
        md_vec_free(&hashes);
    } else if (md_map_has(&c->methods, "__eq__")) {
        DW(d, DF(d, "- (BOOL)isEqual:(id)other { return [other isKindOfClass:[%s class]] && [self op_eq:other]; }", n));
        kw_empty(d->w);
    }
    if (c->is_tuple) {
        IrStrs items = {0};
        for (size_t i = 0; i < fields.count; ++i)
            md_vec_push(&items, box_code(d, DF(d, "self.%s", prop(d, fields.items[i]->name)), ctype(d, fields.items[i]->type)));
        DW(d, DF(d, "- (NSArray *)mdcItems { return @[%s]; }", kit_join(A, &items, ", ")));
        kw_empty(d->w);
        md_vec_free(&items);
    }
    md_vec_free(&fields);
    DW(d, "@end");
    kw_empty(d->w);
    OC(d)->cls_now = NULL;
}

static bool const_init(const IrConst *k) { return k->value->k == IR_CONST && k->value->cv != CV_NONE; }

static bool needs_init(Dyn *d) {
    md_map_each(&d->m->consts, ce) if (!const_init(ce->value)) return true;
    return false;
}

static void init_constants(Dyn *d) {
    if (!needs_init(d)) return;
    DW(d, "static void init_constants(void) {");
    kw_in(d->w);
    push(d);
    md_map_each(&d->m->consts, ce) {
        const IrConst *k = ce->value;
        if (!const_init(k)) DW(d, DF(d, "%s = %s;", ident(d, k->name), conv(d, k->value, ctype(d, k->type))));
    }
    pop(d);
    kw_out(d->w);
    DW(d, "}");
    kw_empty(d->w);
}

static const char *module(Dyn *d) {
    const IrModule *m = d->m;
    MdArena *A = d->A;
    DW(d, DF(d, "// %s: generated by Algodown from %s. Do not edit: change the spec and rebuild.", m->name, d->spec));
    DW(d, "// Build: clang -fobjc-arc -fwrapv main.m mdc.m -framework Foundation -o main   (GNUstep on Linux)");
    DW(d, "#import \"mdc.h\"");
    kw_empty(d->w);
    IrClassVec classes = {0};
    ir_class_order(m, &classes);
    IrStrs names = {0}, protos = {0};
    for (size_t i = 0; i < classes.count; ++i)
        if (!ir_is_interface(classes.items[i])) md_vec_push(&names, cname(d, classes.items[i]->name));
    md_map_each(&m->enums, ee) md_vec_push(&names, cname(d, ee->key));
    for (size_t i = 0; i < classes.count; ++i)
        if (ir_is_interface(classes.items[i])) md_vec_push(&protos, cname(d, classes.items[i]->name));
    if (names.count) DW(d, DF(d, "@class %s;", kit_join(A, &names, ", ")));
    if (protos.count) DW(d, DF(d, "@protocol %s;", kit_join(A, &protos, ", ")));
    if (names.count || protos.count) kw_empty(d->w);
    md_vec_free(&names);
    md_vec_free(&protos);
    md_map_each(&m->enums, ee) enum_(d, ee->value);
    for (size_t i = 0; i < classes.count; ++i) interface(d, classes.items[i]);
    md_map_each(&m->consts, ce) {
        const IrConst *k = ce->value;
        const char *ct = ctype(d, k->type);
        const char *name = ident(d, k->name);
        if (const_init(k)) {
            const char *typed = prim(ct) ? DF(d, "const %s %s", ct, name) : DF(d, "%sconst %s", ct, name);
            DW(d, DF(d, "static %s = %s;", typed, conv(d, k->value, ct)));
        } else {
            DW(d, DF(d, "static %s;", decl(d, ct, name)));
        }
    }
    if (m->consts.live) kw_empty(d->w);
    md_map_each(&m->funcs, fe) DW(d, DF(d, "%s;", func_sig(d, fe->value)));
    DW(d, "static void program_main(void);");
    kw_empty(d->w);
    IrStrs top = {0}, nbody = {0};
    kit_native_source(A, m, &PACK, d->spec, "//", NULL, false, &top, &nbody);
    for (size_t i = 0; i < top.count; ++i) DW(d, top.items[i]);
    for (size_t i = 0; i < nbody.count; ++i) DW(d, nbody.items[i]);
    if (nbody.count) kw_empty(d->w);
    md_vec_free(&top);
    md_vec_free(&nbody);
    for (size_t i = 0; i < classes.count; ++i) implementation(d, classes.items[i]);
    md_vec_free(&classes);
    md_map_each(&m->funcs, fe) {
        const IrFunc *f = fe->value;
        if (!f->native) function(d, f);
    }
    init_constants(d);
    DW(d, "static void program_main(void) {");
    IrStrs none = {0};
    body(d, &m->main, &none, &none, "void");
    DW(d, "}");
    kw_empty(d->w);
    DW(d, "int main(void) {");
    kw_in(d->w);
    DW(d, "@autoreleasepool {");
    kw_in(d->w);
    DW(d, "return mdc_run(^{");
    kw_in(d->w);
    if (needs_init(d)) DW(d, "init_constants();");
    DW(d, "program_main();");
    kw_out(d->w);
    DW(d, "});");
    kw_out(d->w);
    DW(d, "}");
    kw_out(d->w);
    DW(d, "}");
    return kw_text(d->w);
}

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.m", module(d));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.h");
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.m");
    while (OC(d)->scopes.count) pop(d);
    md_vec_free(&OC(d)->scopes);
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    Oc *oc = md_alloc(A, sizeof(Oc));
    memset(oc, 0, sizeof *oc);
    oc->ret = "void";
    d->lang = oc;
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
    d->ops.ident = ident;
    d->ops.mname = mname;
    dyn_func_names(d);
}

/* ------------------------------------------------------------------------------------------------ the pack */

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static char *native_sig(const IrModule *m, const IrFunc *f) { return dyn_native_sig(m, f, setup, func_sig); }

/* gnustep-config's compile and link flags, plus ARC (NULL if there is no GNUstep). */
#if !defined(__APPLE__)
static const char *const *gnustep_flags(const MdHost *host) {
    char *cfg = host->find_program("gnustep-config");
    if (!cfg) return NULL;
    char *objc = host->capture((const char *const[]){cfg, "--objc-flags", NULL});
    char *libs = objc ? host->capture((const char *const[]){cfg, "--base-libs", NULL}) : NULL;
    free(cfg);
    if (!objc || !libs) {
        free(objc);
        free(libs);
        return NULL;
    }
    const char *items[512];
    size_t n = 0;
    for (int part = 0; part < 3; ++part) {
        if (part == 1) {
            items[n++] = bk_keep("-fobjc-arc");
            continue;
        }
        char *text = part == 0 ? objc : libs;
        for (char *tok = strtok(text, " \t\r\n"); tok && n < 510; tok = strtok(NULL, " \t\r\n")) items[n++] = bk_keep(tok);
    }
    items[n] = NULL;
    free(objc);
    free(libs);
    const char *const *out = bk_argv_concat(bk_argv(NULL), items);
    return out;
}
#endif

static char *available(const MdHost *host) {
    char *clang = bk_find_tool(host, (const char *const[]){"clang", NULL}, NULL);
    if (!clang) return bk_strdup("no clang on PATH");
    free(clang);
#if !defined(__APPLE__)
    bk_cmd_reset();
    if (!gnustep_flags(host)) return bk_strdup("no Foundation: install GNUstep (gnustep-config on PATH)");
#endif
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    bk_cmd_reset();
#if defined(_WIN32)
    const char *exe = bk_keepf("%s.exe", project);
#else
    const char *exe = bk_keep(project);
#endif
    char *clang = bk_find_tool(host, (const char *const[]){"clang", NULL}, NULL);
    const char *tool = bk_keep(clang ? clang : "clang");
    free(clang);
    const char *const *argv = bk_argv(tool, "-O1", "-w", "-fwrapv", "-ffp-contract=off", "main.m", "mdc.m", NULL);
    argv = bk_argv_concat(argv, extra);
#if defined(__APPLE__)
    argv = bk_argv_concat(argv, bk_argv("-fobjc-arc", "-framework", "Foundation", NULL));
#else
    argv = bk_argv_concat(argv, gnustep_flags(host));
#endif
    argv = bk_argv_concat(argv, bk_argv("-lm", "-o", exe, NULL));
    return (MdRunCommands){NULL, argv, bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", NULL};
static const char *const TAGS[] = {"objective-c", "objectivec", NULL};
static const char *const COMPILED_WITH[] = {".m", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "objc", "Objective-C", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, COMPILED_WITH, false, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
