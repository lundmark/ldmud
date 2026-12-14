#pragma strong_types, save_types

#define OWN_PRIVILEGE_VIOLATION
#include "/inc/base.inc"
#include "/inc/blueprint.inc"
#include "/inc/deep_eq.inc"
#include "/sys/object_info.h"

#ifdef __BLUEPRINT_UPDATE__
int checks, phase, request, empty_request, loaded_request, scheduled_version;
int legacy_parent_pending, legacy_binding_followup;
int privilege_calls;
object source, target, parent, submitter;
lwobject lightweight;
object *objects = ({});
closure held, inherited_held;
mixed privilege_who, privilege_source, privilege_targets;
string *files = ({});

void cleanup();

int privilege_violation(string operation, mixed who, mixed arg, mixed arg2)
{
    if (operation == "update_blueprint")
    {
        privilege_calls++;
        privilege_who = who;
        privilege_source = arg;
        privilege_targets = arg2;
    }
    return 1;
}

void require(int condition, string description)
{
    checks++;
    if (!condition)
    {
        cleanup();
        shutdown(1);
        raise_error("Blueprint cascade: " + description + "\n");
    }
}

void write_source(string name, string text)
{
    rm(name + ".c");
    write_file(name + ".c", text);
    if (member(files, name) < 0)
        files += ({ name });
}

void remember(object ob)
{
    if (ob && member(objects, ob) < 0)
        objects += ({ ob });
}

string outcome(mapping report)
{
    return sizeof(report["errors"])
           ? report["errors"][0]["code"] : report["status"];
}

int has_blocker(mapping report, string code)
{
    foreach (mapping change : report["variable_changes"])
        foreach (mapping blocker : change["blockers"])
            if (blocker["code"] == code)
                return 1;
    return 0;
}

void scheduled(int version)
{
    scheduled_version = version;
}

void inspect();

void submit(string name, mapping options)
{
    request = update_blueprint(name, 0, options);
    require(update_blueprint_result(request)["status"] == "pending",
            "request is initially pending");
    call_out(#'inspect, __ALARM_TIME__ + 1);
}

void next_case();

void submit_replacement()
{
    require(program_name(parent) == "/cascade_replacement_body.c",
            "replace_program changes the loaded parent's current program");
    submit("cascade_replacement_root", ([ "loaded_parents": 1 ]));
}

void inspect()
{
    mixed failure = catch(funcall(function void()
    {
        mapping report = update_blueprint_result(request);

        if (phase == 0)
        {
            require(report["status"] == "completed" && sizeof(report) == 13,
                    sprintf("zero options preserve the legacy report: %O", report));
            report = update_blueprint_result(empty_request);
            require(report["status"] == "completed" && sizeof(report) == 13,
                    sprintf("empty options preserve the legacy report: %O", report));
            report = update_blueprint_result(loaded_request);
            require(report["status"] == "completed" && sizeof(report) == 13,
                    sprintf("loaded options preserve the legacy report shape: %O",
                            report));
        }
        else if (phase == 1)
            require(report["status"] == "completed",
                    sprintf("parent update completes: %O", report["errors"]));
        else if (phase == 2)
        {
            if (legacy_parent_pending)
            {
                require(report["status"] == "completed"
                        && target.parent_version() == 1,
                        sprintf("legacy child update keeps its captured parent: %O",
                                report));
                legacy_parent_pending = 0;
                target.schedule();
#if __EFUN_DEFINED__(swap)
                swap(parent, 3);
                require(object_info(parent, OI_PROG_SWAPPED),
                        "loaded parent program is swapped before child compilation");
#endif
                submit("cascade_child", ([ "loaded_parents": 1 ]));
                return;
            }
            require(report["status"] == "completed",
                    sprintf("loaded parent update completes: %O", report["errors"]));
            require(target.parent_version() == 2 && target.parent_value() == 41
                    && target.child_value() == 51 && target.added_value() == 7,
                    "changed parent functions and variables use the loaded generation");
            require(funcall(held) == 51, "ordinary named closure survives loaded parent update");
            require(funcall(inherited_held) == 41,
                    "inherited named closure survives loaded parent update");
            require(target.delivery_pending(),
                    "string callout remains queued across the update");
        }
        else if (phase == 3)
        {
            if (legacy_binding_followup == 3)
            {
                require(report["status"] == "completed" && funcall(held) == 31,
                        sprintf("legacy update keeps a reordered named closure: %O",
                                report));
                legacy_binding_followup = 0;
            }
            else
            {
                require(report["status"] == "completed",
                        sprintf("inherit reorder/add completes: %O", report["errors"]));
                require(target.left_value() == 31 && target.right_value() == 41
                        && target.extra_value() == 7 && target.own_value() == 51,
                        "reordered, retained and added inherit values follow identity");
                legacy_binding_followup = 3;
                request = update_blueprint("cascade_order_root");
                call_out(#'inspect, __ALARM_TIME__ + 1);
                return;
            }
        }
        else if (phase == 4)
        {
            require(report["status"] == "completed",
                    sprintf("inherit removal completes: %O", report["errors"]));
            require(target.left_value() == 31 && target.extra_value() == 7
                    && target.own_value() == 51,
                    "removed inherit does not disturb retained declarations");
        }
        else if (phase == 5)
        {
            if (legacy_binding_followup == 6)
            {
                mapping *rows = filter(report["errors"],
                    (: $1["code"] == "HANDLE_DECLARATION_REMOVED"
                       && stringp($1["occurrence"]) :));
                require(sizeof(rows) && rows[0]["occurrence"] == "$/n0",
                        sprintf("legacy removal reports the translated binding: %O %O",
                                outcome(report),
                                sizeof(rows) ? rows[0]["occurrence"] : 0));
                legacy_binding_followup = 0;
            }
            else if (legacy_binding_followup == 5)
            {
                require(report["status"] == "completed" && funcall(held) == 51,
                        sprintf("legacy update keeps a duplicate variable binding: %O",
                                report));
                write_source("cascade_duplicate_root",
                    "inherit \"cascade_duplicate_sibling\";\n");
                legacy_binding_followup = 6;
                request = update_blueprint("cascade_duplicate_root");
                call_out(#'inspect, __ALARM_TIME__ + 1);
                return;
            }
            else
            {
                mapping change = sizeof(report["variable_changes"])
                                 ? report["variable_changes"][0] : 0;
                require(report["status"] == "completed" && mappingp(change),
                        sprintf("duplicate normal inherits complete: %O", report));
                string *paths = map(change["matched"], (: $1["occurrence"] :));
                require(member(paths, "$/n:/cascade_duplicate_parent:0") >= 0
                        && member(paths, "$/n:/cascade_duplicate_parent:1") >= 0,
                        sprintf("duplicate normal inherits have stable occurrences: %O", paths));
                require(deep_eq(target.values(), ({51, 52})) && funcall(held) == 51,
                        sprintf("duplicate inherit values follow their occurrences: %O",
                                target.values()));
                legacy_binding_followup = 5;
                request = update_blueprint("cascade_duplicate_root");
                call_out(#'inspect, __ALARM_TIME__ + 1);
                return;
            }
        }
        else if (phase == 6)
        {
            mapping change = sizeof(report["variable_changes"])
                             ? report["variable_changes"][0] : 0;
            require(report["status"] == "completed" && mappingp(change),
                    sprintf("virtual diamond reorder completes: %O", report));
            string *paths = map(change["matched"], (: $1["occurrence"] :));
            require(member(paths, "v:/cascade_virtual_base") >= 0
                    && target.shared_value() == 61 && target.left_value() == 62
                    && target.right_value() == 63 && target.leaf_value() == 64,
                    sprintf("virtual diamond retains shared and arm identities: %O", paths));
        }
        else if (phase == 7)
            require(outcome(report) == "SCHEMA_INCOMPATIBLE"
                    && has_blocker(report, "INHERIT_KIND_CHANGED")
                    && target.value() == 71,
                    sprintf("inherit kind flip is refused specifically: %O", report));
        else if (phase == 8)
            require(outcome(report) == "SCHEMA_INCOMPATIBLE"
                    && has_blocker(report, "DECLARATION_IDENTITY_CHANGED")
                    && target.value() == 81,
                    sprintf("same-program declaration path move is refused: %O", report));
        else if (phase == 9)
            require(report["status"] == "completed" && target.value() == 7,
                    sprintf("cross-program declaration move defaults the addition: %O",
                            report));
        else if (phase == 10)
            require(report["status"] == "completed",
                    sprintf("explicit closure parent update completes: %O", report["errors"]));
        else if (phase == 11)
        {
            mapping *rows = filter(report["errors"],
                (: $1["code"] == "HANDLE_DECLARATION_REMOVED"
                   && stringp($1["occurrence"]) :));
            require(outcome(report) == "HANDLE_DECLARATION_REMOVED"
                    && sizeof(rows)
                    && rows[0]["occurrence"]
                       == "$/n:/cascade_explicit_parent:0"
                    && rows[0]["dispatch"]
                       == "$/n:/cascade_explicit_parent:0"
                    && funcall(held) == 1 && funcall(inherited_held) == 31,
                    sprintf("explicit inherited-program closure row is stable: %O %O; outcome %O",
                            sizeof(rows) ? rows[0]["occurrence"] : 0,
                            sizeof(rows) ? rows[0]["dispatch"] : 0,
                            outcome(report)));
        }
        else if (phase == 12)
            require(report["status"] == "completed" && funcall(inherited_held) == 31,
                    sprintf("explicit closure into unchanged parent survives: %O", report));
        else if (phase == 13)
            require(outcome(report) == "SCHEMA_INCOMPATIBLE"
                    && has_blocker(report, "INHERITANCE_CHANGED"),
                    sprintf("legacy graph change keeps INHERITANCE_CHANGED: %O", report));
        else if (phase == 14)
        {
            require(report["status"] == "completed" && !find_object("cascade_fallback_parent"),
                    sprintf("unloaded parent falls back without loading: %O", report["errors"]));
            require(target.parent_version() == 1 && target.local_value() == 121,
                    "fallback candidate retains captured parent program and local state");
            require(scheduled_version == 2,
                    "string callout survives and dispatches through the updated program");
        }
        else if (phase == 15)
            require(report["status"] == "completed" && source.version() == 2
                    && lightweight.version() == 1,
                    sprintf("lightweight object keeps its old program: %O", report));
        else if (phase == 16)
        {
            require(report["status"] == "completed" && target.child_version() == 2,
                    sprintf("loaded replaced blueprint supplies its current program: %O",
                            report));
            msg("BLUEPRINT_CASCADE_LOADED_PARENTS: %d checks passed.\n", checks);
            cleanup();
            shutdown(0);
            return;
        }
        phase++;
        next_case();
    }); publish);
    if (failure)
    {
        cleanup();
        shutdown(1);
    }
}

void next_case()
{
    if (phase == 1)
    {
        write_source("cascade_parent",
            "#pragma strong_types,save_types,init_variables\n"
            "int removed=3; int kept=5;\n"
            "void set_parent(int n){kept=n;} int parent_value(){return kept;}\n"
            "int parent_version(){return 1;} int removed_function(){return removed;}\n");
        write_source("cascade_child",
            "#pragma strong_types,save_types,init_variables\n"
            "inherit \"cascade_parent\"; int child=9;\n"
            "void set_child(int n){child=n;} int child_value(){return child;}\n"
            "closure held(){return #'child_value;} closure parent_held(){return #'parent_value;}\n"
            "void schedule(){call_out(\"deliver\",4*__ALARM_TIME__);}\n"
            "int delivery_pending(){return find_call_out(\"deliver\")>=0;}\n"
            "void deliver(){load_object(\"master\").scheduled(parent_version());}\n");
        parent = load_object("cascade_parent"); remember(parent);
        source = load_object("cascade_child"); remember(source);
        target = clone_object(source); remember(target);
        target.set_parent(41); target.set_child(51); held = target.held();
        inherited_held = target.parent_held();
        write_source("cascade_parent",
            "#pragma strong_types,save_types,init_variables\n"
            "int kept=5; int added=7;\n"
            "int parent_version(){return 2;} int parent_value(){return kept;}\n"
            "void set_parent(int n){kept=n;} int added_value(){return added;}\n");
        submit("cascade_parent", ([]));
    }
    else if (phase == 2)
    {
        write_source("cascade_child",
            "#pragma strong_types,save_types,init_variables\n"
            "inherit \"cascade_parent\"; int child=9; int child_added=11;\n"
            "void set_child(int n){child=n;} int child_value(){return child;}\n"
            "closure held(){return #'child_value;} closure parent_held(){return #'parent_value;}\n"
            "void schedule(){call_out(\"deliver\",4*__ALARM_TIME__);}\n"
            "int delivery_pending(){return find_call_out(\"deliver\")>=0;}\n"
            "void deliver(){load_object(\"master\").scheduled(parent_version());}\n");
        legacy_parent_pending = 1;
        request = update_blueprint("cascade_child");
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 3)
    {
        write_source("cascade_order_left",
            "private int left=1; void set_left(int n){left=n;} int left_value(){return left;}\n");
        write_source("cascade_order_right",
            "private int right=2; void set_right(int n){right=n;} int right_value(){return right;}\n");
        write_source("cascade_order_extra",
            "private int extra=7; int extra_value(){return extra;}\n");
        remember(load_object("cascade_order_extra"));
        write_source("cascade_order_root",
            "inherit \"cascade_order_left\"; inherit \"cascade_order_right\";\n"
            "private int own=3; void set_own(int n){own=n;} int own_value(){return own;}"
            "closure left_held(){return #'left_value;}\n");
        source = load_object("cascade_order_root"); remember(source);
        target = clone_object(source); remember(target);
        target.set_left(31); target.set_right(41); target.set_own(51);
        held = target.left_held();
        write_source("cascade_order_root",
            "inherit \"cascade_order_extra\"; inherit \"cascade_order_right\";"
            "inherit \"cascade_order_left\";\n"
            "private int own=3; void set_own(int n){own=n;} int own_value(){return own;}"
            "closure left_held(){return #'left_value;}\n");
        submit("cascade_order_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 4)
    {
        write_source("cascade_order_root",
            "inherit \"cascade_order_extra\"; inherit \"cascade_order_left\";\n"
            "private int own=3; void set_own(int n){own=n;} int own_value(){return own;}\n");
        submit("cascade_order_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 5)
    {
        write_source("cascade_duplicate_parent",
            "public int duplicated=1;\n");
        write_source("cascade_duplicate_sibling", "private int sibling=9;\n");
        write_source("cascade_duplicate_root",
            "inherit \"cascade_duplicate_sibling\";"
            "inherit \"cascade_duplicate_parent\"; inherit \"cascade_duplicate_parent\";\n"
            "void set_values(){funcall(lambda(0,({#'=,symbol_variable(1),51})));"
            "funcall(lambda(0,({#'=,symbol_variable(2),52})));}"
            "closure held_value(){return symbol_variable(1);}"
            "int *values(){return ({funcall(symbol_variable(1)),"
            "funcall(symbol_variable(2))});}\n");
        source = load_object("cascade_duplicate_root"); remember(source);
        target = clone_object(source); remember(target);
        target.set_values();
        held = target.held_value();
        write_source("cascade_duplicate_root",
            "inherit \"cascade_duplicate_parent\"; inherit \"cascade_duplicate_parent\";"
            "inherit \"cascade_duplicate_sibling\";\n"
            "void set_values(){funcall(lambda(0,({#'=,symbol_variable(0),51})));"
            "funcall(lambda(0,({#'=,symbol_variable(1),52})));}"
            "closure held_value(){return symbol_variable(0);}"
            "int *values(){return ({funcall(symbol_variable(0)),"
            "funcall(symbol_variable(1))});}\n");
        submit("cascade_duplicate_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 6)
    {
        write_source("cascade_virtual_base",
            "private int shared=1; void set_shared(int n){shared=n;} int shared_value(){return shared;}\n");
        write_source("cascade_virtual_left",
            "virtual inherit \"cascade_virtual_base\"; private int left=2;"
            "void set_left(int n){left=n;} int left_value(){return left;}\n");
        write_source("cascade_virtual_right",
            "virtual inherit \"cascade_virtual_base\"; private int right=3;"
            "void set_right(int n){right=n;} int right_value(){return right;}\n");
        write_source("cascade_virtual_leaf",
            "inherit \"cascade_virtual_left\"; inherit \"cascade_virtual_right\";"
            "private int leaf=4; void set_leaf(int n){leaf=n;} int leaf_value(){return leaf;}\n");
        source = load_object("cascade_virtual_leaf"); remember(source);
        target = clone_object(source); remember(target);
        target.set_shared(61); target.set_left(62); target.set_right(63); target.set_leaf(64);
        write_source("cascade_virtual_leaf",
            "inherit \"cascade_virtual_right\"; inherit \"cascade_virtual_left\";"
            "private int leaf=4; void set_leaf(int n){leaf=n;} int leaf_value(){return leaf;}\n");
        submit("cascade_virtual_leaf", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 7)
    {
        write_source("cascade_kind_parent",
            "private int state=1; void set(int n){state=n;} int value(){return state;}\n");
        write_source("cascade_kind_root", "inherit \"cascade_kind_parent\";\n");
        source = load_object("cascade_kind_root"); remember(source);
        target = clone_object(source); remember(target); target.set(71);
        write_source("cascade_kind_root", "virtual inherit \"cascade_kind_parent\";\n");
        submit("cascade_kind_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 8)
    {
        write_source("cascade_path_parent",
            "private int state=7; void set(int n){state=n;} int value(){return state;}\n");
        write_source("cascade_path_middle", "inherit \"cascade_path_parent\";\n");
        remember(load_object("cascade_path_middle"));
        write_source("cascade_path_root", "inherit \"cascade_path_parent\";\n");
        source = load_object("cascade_path_root"); remember(source);
        target = clone_object(source); remember(target); target.set(81);
        write_source("cascade_path_root", "inherit \"cascade_path_middle\";\n");
        submit("cascade_path_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 9)
    {
        write_source("cascade_move_parent",
            "private int state=7; void set(int n){state=n;} int value(){return state;}\n");
        remember(load_object("cascade_move_parent"));
        write_source("cascade_move_root",
            "private int state=1; void set(int n){state=n;} int value(){return state;}\n");
        source = load_object("cascade_move_root"); remember(source);
        target = clone_object(source); remember(target); target.set(91);
        write_source("cascade_move_root", "inherit \"cascade_move_parent\";\n");
        submit("cascade_move_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 10)
    {
        write_source("cascade_explicit_parent", "int answer(){return 1;}\n");
        write_source("cascade_explicit_stable", "int stable_answer(){return 31;}\n");
        write_source("cascade_explicit_root",
            "inherit \"cascade_explicit_parent\"; inherit \"cascade_explicit_stable\";"
            "closure explicit(){return #'cascade_explicit_parent::answer;}"
            "closure stable(){return #'cascade_explicit_stable::stable_answer;}\n");
        parent = load_object("cascade_explicit_parent"); remember(parent);
        source = load_object("cascade_explicit_root"); remember(source);
        target = clone_object(source); remember(target); held = target.explicit();
        inherited_held = target.stable();
        write_source("cascade_explicit_parent", "int answer(){return 2;}\n");
        submit("cascade_explicit_parent", ([]));
    }
    else if (phase == 11)
    {
        submit("cascade_explicit_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 12)
    {
        held = 0;
        submit("cascade_explicit_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 13)
    {
        write_source("cascade_legacy_left", "private int left=1;\n");
        write_source("cascade_legacy_right", "private int right=2;\n");
        write_source("cascade_legacy_root",
            "inherit \"cascade_legacy_left\"; inherit \"cascade_legacy_right\";\n");
        source = load_object("cascade_legacy_root"); remember(source);
        target = clone_object(source); remember(target);
        write_source("cascade_legacy_root",
            "inherit \"cascade_legacy_right\"; inherit \"cascade_legacy_left\";\n");
        request = update_blueprint("cascade_legacy_root");
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 14)
    {
        write_source("cascade_fallback_parent", "int parent_version(){return 1;}\n");
        write_source("cascade_fallback_root",
            "inherit \"cascade_fallback_parent\"; private int local=1;"
            "void set_local(int n){local=n;} int local_value(){return local;}\n");
        parent = load_object("cascade_fallback_parent"); remember(parent);
        source = load_object("cascade_fallback_root"); remember(source);
        target = clone_object(source); remember(target); target.set_local(121);
        destruct(parent); parent = 0;
        write_source("cascade_fallback_parent", "int parent_version(){return 2;}\n");
        write_source("cascade_fallback_root",
            "inherit \"cascade_fallback_parent\"; private int added=7; private int local=1;"
            "void set_local(int n){local=n;} int local_value(){return local;}\n");
        submit("cascade_fallback_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 15)
    {
        write_source("cascade_lightweight",
            "#pragma strong_types,save_types,lightweight\n"
            "int version(){return 1;}\n");
        source = load_object("cascade_lightweight"); remember(source);
        lightweight = new_lwobject("/cascade_lightweight");
        write_source("cascade_lightweight",
            "#pragma strong_types,save_types,lightweight\n"
            "int version(){return 2;}\n");
        submit("cascade_lightweight", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 16)
    {
        write_source("cascade_replacement_body", "int version(){return 2;}\n");
        write_source("cascade_replacement_parent",
            "inherit \"cascade_replacement_body\";"
            "int version(){return 1;}"
            "void replace_now(){replace_program(\"cascade_replacement_body\");}\n");
        write_source("cascade_replacement_root",
            "inherit \"cascade_replacement_parent\";"
            "int child_version(){return version();}\n");
        parent = load_object("cascade_replacement_parent"); remember(parent);
        source = load_object("cascade_replacement_root"); remember(source);
        target = clone_object(source); remember(target);
        require(target.child_version() == 1, "replacement parent starts on its own program");
        parent.replace_now();
        call_out(#'submit_replacement, __ALARM_TIME__ + 1);
    }
}

void cleanup()
{
    remove_call_out(#'inspect);
    remove_call_out(#'submit_replacement);
    foreach (object ob : objects)
        if (ob)
            destruct(ob);
    foreach (string name : files)
    {
        object ob = find_object(name);
        if (ob)
            destruct(ob);
        rm(name + ".c");
    }
    objects = ({});
    files = ({});
    lightweight = 0;
}

void run_test()
{
    call_out(#'shutdown, 240 * __ALARM_TIME__, 1);
    write_source("cascade_options", "int value(){return 1;}\n");
    source = load_object("cascade_options"); remember(source);
    write_source("cascade_submitter",
        "int submit(string source, mapping options)"
        "{return update_blueprint(source,0,options);}\n");
    submitter = load_object("cascade_submitter"); remember(submitter);
    require(!!catch(update_blueprint("cascade_options", 0,
                                    ([ "unknown": 1 ]))),
            "unknown option is rejected");
    require(!!catch(update_blueprint("cascade_options", 0,
                                    ([ "loaded_parents": "yes" ]))),
            "loaded_parents requires an integer");
    require(!!catch(update_blueprint("cascade_options", 0,
                                    ([ "loaded_parents": 2 ]))),
            "loaded_parents accepts only zero or one");
    require(!!catch(update_blueprint(source, 0,
                                    ([ "loaded_parents": 1 ]))),
            "options require a string source");
    privilege_calls = 0;
    empty_request = submitter.submit("cascade_options", ([:0]));
    require(privilege_calls == 1 && privilege_who == submitter
            && privilege_source == "cascade_options" && privilege_targets == 0,
            sprintf("empty options preserve the four privilege arguments: %O %O %O %O",
                    privilege_calls, privilege_who, privilege_source,
                    privilege_targets));
    write_source("cascade_loaded_options", "int value(){return 1;}\n");
    remember(load_object("cascade_loaded_options"));
    privilege_calls = 0;
    loaded_request = submitter.submit("cascade_loaded_options",
                                      ([ "loaded_parents": 1 ]));
    require(privilege_calls == 1 && privilege_who == submitter
            && privilege_source == "cascade_loaded_options"
            && privilege_targets == 0,
            "loaded options preserve the four privilege arguments");
    write_source("cascade_zero_options", "int value(){return 1;}\n");
    remember(load_object("cascade_zero_options"));
    privilege_calls = 0;
    request = submitter.submit("cascade_zero_options",
                               ([ "loaded_parents": 0 ]));
    require(update_blueprint_result(request)["status"] == "pending",
            "zero-options request is initially pending");
    call_out(#'inspect, __ALARM_TIME__ + 1);
    require(privilege_calls == 1 && privilege_who == submitter
            && privilege_source == "cascade_zero_options"
            && privilege_targets == 0,
            "zero options preserve the four privilege arguments");
}
#else
void run_test() { shutdown(0); }
#endif

string *epilog(int eflag)
{
    if (catch(run_test(); publish))
        shutdown(1);
    return 0;
}
