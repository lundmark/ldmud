#pragma strong_types, save_types

#define OWN_PRIVILEGE_VIOLATION
#include "/inc/base.inc"
#include "/inc/blueprint.inc"
#include "/inc/deep_eq.inc"
#include "/sys/object_info.h"

#ifdef __BLUEPRINT_UPDATE__
int checks, phase, request, empty_request, loaded_request, cascade_zero_request;
int scheduled_version;
int legacy_parent_pending, legacy_binding_followup;
int privilege_calls, cascade_privilege_calls;
int deny_cascade, change_during_approval, mutate_cascade_programs;
object source, target, parent, submitter;
object base_clone, middle_clone, leaf_blueprint, light_blueprint;
lwobject lightweight;
object *objects = ({});
closure held, inherited_held;
mixed privilege_who, privilege_source, privilege_targets;
mixed cascade_privilege_who, cascade_privilege_root, cascade_privilege_programs;
string *files = ({});

void cleanup();
void remember(object ob);

int privilege_violation(string operation, mixed who, mixed arg, mixed arg2)
{
    if (operation == "update_blueprint")
    {
        privilege_calls++;
        privilege_who = who;
        privilege_source = arg;
        privilege_targets = arg2;
    }
    else if (operation == "update_blueprint_cascade")
    {
        cascade_privilege_calls++;
        cascade_privilege_who = who;
        cascade_privilege_root = arg;
        cascade_privilege_programs = arg2 + ({});
        if (mutate_cascade_programs)
        {
            mutate_cascade_programs = 0;
            arg2[0] = 0;
        }
        if (change_during_approval)
        {
            change_during_approval = 0;
            remember(load_object("cascade_changed_late"));
        }
        if (deny_cascade)
            return 0;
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

string variable_declarations(string prefix, int count)
{
    string result = "";

    for (int i = 0; i < count; i++)
        result += sprintf("private int %s%d=%d;\n", prefix, i, i);
    return result;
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

void submit_completed_replacement()
{
    mixed error;

    require(object_info(source, OI_REPLACED),
            "replace_program completes before cascade admission");
    error = catch(submitter.submit("cascade_completed_base",
                                   ([ "cascade": 1 ])); publish);
    require(stringp(error) && strstr(error, "unsupported object") >= 0,
            sprintf("cascade identifies a completed replaced dependent: %O",
                    error));
    phase++;
    next_case();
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
            report = update_blueprint_result(cascade_zero_request);
            require(report["status"] == "completed" && sizeof(report) == 13,
                    sprintf("cascade zero preserves the legacy report: %O", report));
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
        }
        else if (phase == 17)
        {
            mapping *steps = report["steps"];

            require(report["status"] == "completed" && sizeof(report) == 14,
                    sprintf("direct cascade completes with steps: %O", report));
            require(sizeof(steps) == 2
                    && steps[0]["origin"] == "/cascade_direct_base"
                    && steps[1]["origin"] == "/cascade_direct_child"
                    && steps[0]["status"] == "completed"
                    && steps[1]["status"] == "completed"
                    && sizeof(steps[0]["result"]) == 13
                    && sizeof(steps[1]["result"]) == 13,
                    sprintf("direct cascade reports parents-first step results: %O",
                            steps));
            require(parent.version() == 2 && parent.value() == 171
                    && target.version() == 2 && target.value() == 172
                    && target.parent_value() == 171,
                    "direct cascade updates both families and preserves their state");
            require(cascade_privilege_calls == 1
                    && cascade_privilege_who == submitter
                    && cascade_privilege_root == "/cascade_direct_base"
                    && deep_eq(cascade_privilege_programs,
                               ({ "/cascade_direct_base",
                                  "/cascade_direct_child" })),
                    sprintf("cascade approval receives caller, root and sorted programs: %O %O %O %O",
                            cascade_privilege_calls, cascade_privilege_who,
                            cascade_privilege_root, cascade_privilege_programs));
        }
        else if (phase == 18)
        {
            mapping *steps = report["steps"];

            require(report["status"] == "completed" && sizeof(steps) == 4
                    && deep_eq(map(steps, (: $1["origin"] :)),
                       ({ "/cascade_multi_base", "/cascade_multi_light",
                          "/cascade_multi_middle",
                          "/cascade_multi_leaf" }))
                    && sizeof(filter(steps,
                        (: $1["status"] != "completed" :))) == 0,
                    sprintf("multilevel cascade is parents first: %O %O %O",
                            map(steps, (: $1["origin"] :)),
                            map(steps, (: $1["status"] :)),
                            map(steps, (: $1["result"]
                                          ? outcome($1["result"]) : "no_result" :))));
            require(parent.version() == 2 && parent.base_value() == 181
                    && base_clone.version() == 2 && base_clone.base_value() == 182
                    && source.version() == 2 && source.base_value() == 183
                    && source.middle_value() == 184
                    && middle_clone.version() == 2
                    && middle_clone.base_value() == 185
                    && middle_clone.middle_value() == 186
                    && leaf_blueprint.version() == 2
                    && leaf_blueprint.base_value() == 187
                    && leaf_blueprint.middle_value() == 188
                    && leaf_blueprint.leaf_value() == 189
                    && target.version() == 2 && target.base_value() == 190
                    && target.middle_value() == 191
                    && target.leaf_value() == 192
                    && target.compiled_middle_version() == 2
                    && lightweight.version() == 1,
                    "multilevel cascade preserves variables in every family");
        }
        else if (phase == 19)
        {
            mapping *steps = report["steps"];

            require(deep_eq(map(steps, (: $1["origin"] :)),
                            ({ "/cascade_stop_base", "/cascade_stop_middle",
                               "/cascade_stop_bad", "/cascade_stop_later" }))
                    && deep_eq(map(steps, (: $1["status"] :)),
                               ({ "completed", "completed", "failed",
                                  "not_run" }))
                    && !steps[3]["result"],
                    sprintf("cascade stops at the first failure: %O", steps));
            require(parent.version() == 2 && source.version() == 2
                    && leaf_blueprint.version() == 1 && target.version() == 1,
                    "committed steps stay committed and later steps do not run");
        }
        else if (phase == 20)
            require(report["status"] == "completed",
                    sprintf("reserved cascade completes: %O", report));
        else if (phase == 21)
        {
            require(outcome(report) == "CASCADE_CHANGED"
                    && parent.version() == 1 && source.version() == 1,
                    sprintf("execution refuses a changed approved set before updates: %O",
                            report));
        }
        else if (phase == 22)
        {
            require(outcome(report) == "SOURCE_INVALIDATED",
                    sprintf("execution detects an invalidated root source first: %O",
                            report));
            garbage_collection();
            require(outcome(update_blueprint_result(request))
                    == "SOURCE_INVALIDATED",
                    "failed cascade report survives garbage collection");
        }
        else if (phase == 24)
            require(report["status"] == "completed" && source.version() == 2
                    && target.bridge_version() == 1,
                    sprintf("bridge reload leaves its old dependent unchanged: %O",
                            report));
        else if (phase == 25)
        {
            mapping *steps = report["steps"];

            require(report["status"] == "completed"
                    && deep_eq(map(steps, (: $1["origin"] :)),
                               ({ "/cascade_name_base",
                                  "/cascade_name_bridge",
                                  "/cascade_name_leaf" }))
                    && target.version() == 2 && target.bridge_version() == 2,
                    sprintf("cascade closes dependencies by canonical family name: %O",
                            steps));
        }
        else if (phase == 26)
            require(report["status"] == "completed" && source.version() == 2,
                    sprintf("hidden-intermediate parent reload completes: %O",
                            report));
        else if (phase == 28)
            require(report["status"] == "completed" && parent.version() == 2,
                    sprintf("cycle root reload completes: %O", report));
        else if (phase == 29)
        {
            mapping *steps = report["steps"];

            require(outcome(report) == "CASCADE_ORDER_CHANGED"
                    && deep_eq(map(steps, (: $1["origin"] :)),
                               ({ "/cascade_cycle_root",
                                  "/cascade_cycle_parent" }))
                    && deep_eq(map(steps, (: $1["status"] :)),
                               ({ "failed", "not_run" }))
                    && parent.version() == 2 && source.version() == 1,
                    sprintf("cascade refuses a candidate inheriting a later cyclic family: %O",
                            steps));
        }
        else if (phase == 30)
        {
            mapping *steps = report["steps"];

            require(report["status"] == "completed"
                    && deep_eq(map(steps, (: $1["origin"] :)),
                               ({ "/cascade_order_base",
                                  "/cascade_order_leaf",
                                  "/cascade_order_middle" }))
                    && deep_eq(map(steps, (: $1["status"] :)),
                               ({ "completed", "failed", "not_run" }))
                    && outcome(steps[1]["result"])
                       == "CASCADE_ORDER_CHANGED"
                    && !steps[2]["result"]
                    && parent.version() == 2 && target.version() == 1
                    && source.version() == 1,
                    sprintf("cascade stops when a candidate adds a later family: %O",
                            steps));
        }
        else if (phase == 31)
            require(report["status"] == "completed"
                    && source.version() == 2,
                    sprintf("cascade discovery restores a swapped program: %O",
                            report));
        else if (phase == 32)
        {
#ifdef __BLUEPRINT_UPDATE_TESTING__
            mapping *steps = report["steps"];

            require(sizeof(steps) == 3
                    && steps[0]["status"] == "completed"
                    && steps[1]["status"] == "failed"
                    && steps[2]["status"] == "not_run"
                    && outcome(steps[1]["result"])
                       == "SCHEMA_INCOMPATIBLE"
                    && has_blocker(steps[1]["result"], "SCHEMA_WORK_LIMIT"),
                    sprintf("cascade steps share one work allowance: %O %O",
                            map(steps, (: $1["status"] :)),
                            map(steps, (: $1["result"]
                                          ? outcome($1["result"]) : 0 :))));
#endif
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
    else if (phase == 17)
    {
        write_source("cascade_direct_base",
            "private int state=1; void set(int n){state=n;}"
            "int value(){return state;} int version(){return 1;}\n");
        write_source("cascade_direct_child",
            "inherit \"cascade_direct_base\"; private int child=2;"
            "void set_child(int n){child=n;} int value(){return child;}"
            "int parent_value(){return cascade_direct_base::value();}"
            "int version(){return 1;}\n");
        parent = load_object("cascade_direct_base"); remember(parent);
        source = load_object("cascade_direct_child"); remember(source);
        target = clone_object(source); remember(target);
        parent.set(171); target.set(171); target.set_child(172);
        write_source("cascade_direct_base",
            "private int added=7; private int state=1;"
            "void set(int n){state=n;} int value(){return state;}"
            "int version(){return 2;}\n");
        write_source("cascade_direct_child",
            "inherit \"cascade_direct_base\"; private int added=8;"
            "private int child=2; void set_child(int n){child=n;}"
            "int value(){return child;}"
            "int parent_value(){return cascade_direct_base::value();}"
            "int version(){return 2;}\n");
        cascade_privilege_calls = 0;
        mutate_cascade_programs = 1;
        request = submitter.submit("cascade_direct_base", ([ "cascade": 1 ]));
        mapping pending = update_blueprint_result(request);
        require(pending["status"] == "pending"
                && deep_eq(map(pending["steps"], (: $1["status"] :)),
                           ({ "pending", "pending" })),
                sprintf("direct cascade steps are initially pending: %O",
                        pending["steps"]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 18)
    {
        write_source("cascade_multi_base",
            "private int base=1; void set_base(int n){base=n;}"
            "int base_value(){return base;} int version(){return 1;}\n");
        write_source("cascade_multi_middle",
            "inherit \"cascade_multi_base\"; private int middle=2;"
            "void set_middle(int n){middle=n;}"
            "int middle_value(){return middle;} int version(){return 1;}\n");
        write_source("cascade_multi_light",
            "#pragma strong_types,save_types,lightweight\n"
            "inherit \"cascade_multi_base\"; int version(){return 1;}\n");
        write_source("cascade_multi_leaf",
            "inherit \"cascade_multi_base\"; inherit \"cascade_multi_middle\";"
            "private int leaf=3;"
            "void set_leaf(int n){leaf=n;}"
            "int leaf_value(){return leaf;} int version(){return 1;}"
            "int compiled_middle_version()"
            "{return cascade_multi_middle::version();}\n");
        parent = load_object("cascade_multi_base"); remember(parent);
        base_clone = clone_object(parent); remember(base_clone);
        source = load_object("cascade_multi_middle"); remember(source);
        middle_clone = clone_object(source); remember(middle_clone);
        light_blueprint = load_object("cascade_multi_light");
        remember(light_blueprint);
        lightweight = new_lwobject("/cascade_multi_light");
        leaf_blueprint = load_object("cascade_multi_leaf"); remember(leaf_blueprint);
        target = clone_object(leaf_blueprint); remember(target);
        parent.set_base(181); base_clone.set_base(182);
        source.set_base(183); source.set_middle(184);
        middle_clone.set_base(185); middle_clone.set_middle(186);
        leaf_blueprint.set_base(187); leaf_blueprint.set_middle(188);
        leaf_blueprint.set_leaf(189); target.set_base(190);
        target.set_middle(191); target.set_leaf(192);
        write_source("cascade_multi_base",
            "private int added=7; private int base=1;"
            "void set_base(int n){base=n;} int base_value(){return base;}"
            "int version(){return 2;}\n");
        write_source("cascade_multi_middle",
            "inherit \"cascade_multi_base\"; private int added=8;"
            "private int middle=2; void set_middle(int n){middle=n;}"
            "int middle_value(){return middle;} int version(){return 2;}\n");
        write_source("cascade_multi_light",
            "#pragma strong_types,save_types,lightweight\n"
            "inherit \"cascade_multi_base\"; int version(){return 2;}\n");
        write_source("cascade_multi_leaf",
            "inherit \"cascade_multi_base\"; inherit \"cascade_multi_middle\";"
            "private int added=9;"
            "private int leaf=3; void set_leaf(int n){leaf=n;}"
            "int leaf_value(){return leaf;} int version(){return 2;}"
            "int compiled_middle_version()"
            "{return cascade_multi_middle::version();}\n");
#if __EFUN_DEFINED__(swap)
        swap(middle_clone, 2);
        require(object_info(middle_clone, OI_VAR_SWAPPED),
                "dependent clone variables are swapped before cascade admission");
#endif
        request = submitter.submit("cascade_multi_base", ([ "cascade": 1 ]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 19)
    {
        write_source("cascade_stop_base", "int version(){return 1;}\n");
        write_source("cascade_stop_middle",
            "inherit \"cascade_stop_base\"; int version(){return 1;}\n");
        write_source("cascade_stop_bad",
            "inherit \"cascade_stop_middle\"; int version(){return 1;}\n");
        write_source("cascade_stop_later",
            "inherit \"cascade_stop_middle\"; int version(){return 1;}\n");
        parent = load_object("cascade_stop_base"); remember(parent);
        source = load_object("cascade_stop_middle"); remember(source);
        leaf_blueprint = load_object("cascade_stop_bad"); remember(leaf_blueprint);
        target = load_object("cascade_stop_later"); remember(target);
        write_source("cascade_stop_base", "int version(){return 2;}\n");
        write_source("cascade_stop_middle",
            "inherit \"cascade_stop_base\"; int version(){return 2;}\n");
        write_source("cascade_stop_bad",
            "inherit \"cascade_stop_middle\"; int version( { return 2; }\n");
        write_source("cascade_stop_later",
            "inherit \"cascade_stop_middle\"; int version(){return 2;}\n");
        request = submitter.submit("cascade_stop_base", ([ "cascade": 1 ]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 20)
    {
        write_source("cascade_missing_base", "int version(){return 1;}\n");
        write_source("cascade_missing_middle",
            "inherit \"cascade_missing_base\";\n");
        write_source("cascade_missing_leaf",
            "inherit \"cascade_missing_middle\";\n");
        parent = load_object("cascade_missing_base"); remember(parent);
        target = load_object("cascade_missing_leaf"); remember(target);
        source = find_object("cascade_missing_middle");
        require(!!source, "leaf compilation loads the intermediate blueprint");
        destruct(source); source = 0;
        require(!find_object("cascade_missing_middle"),
                "intermediate program has no loaded blueprint");
        mixed error = catch(submitter.submit("cascade_missing_base",
                                             ([ "cascade": 1 ])); publish);
        require(stringp(error)
                && strstr(error, "cascade dependent has no loaded blueprint") >= 0,
                sprintf("cascade identifies an inherited-only intermediate: %O",
                        error));

        write_source("cascade_pending_base", "int version(){return 1;}\n");
        write_source("cascade_pending_child",
            "inherit \"cascade_pending_base\";"
            "void replace_now(){replace_program(\"cascade_pending_base\");}\n");
        parent = load_object("cascade_pending_base"); remember(parent);
        source = load_object("cascade_pending_child"); remember(source);
        source.replace_now();
        error = catch(submitter.submit("cascade_pending_base",
                                       ([ "cascade": 1 ])); publish);
        require(stringp(error) && strstr(error, "pending replace_program") >= 0,
                sprintf("cascade identifies a pending replaced dependent: %O",
                        error));

        write_source("cascade_legacy_reserved_base",
            "int version(){return 1;}\n");
        write_source("cascade_legacy_reserved_child",
            "inherit \"cascade_legacy_reserved_base\";"
            "int version(){return 1;}\n");
        parent = load_object("cascade_legacy_reserved_base"); remember(parent);
        source = load_object("cascade_legacy_reserved_child"); remember(source);
        write_source("cascade_legacy_reserved_child",
            "inherit \"cascade_legacy_reserved_base\";"
            "int version(){return 2;}\n");
        int legacy_request = update_blueprint("cascade_legacy_reserved_child");
        require(update_blueprint_result(legacy_request)["status"] == "pending",
                "legacy request reserves its family");
        int cascade_calls = cascade_privilege_calls;
        error = catch(submitter.submit("cascade_legacy_reserved_base",
                                       ([ "cascade": 1 ])); publish);
        require(stringp(error)
                && strstr(error, "family already has a pending request") >= 0
                && cascade_privilege_calls == cascade_calls,
                sprintf("legacy request blocks cascade before approval: %O %O %O",
                        error, cascade_privilege_calls, cascade_calls));

        write_source("cascade_reserved_base", "int version(){return 1;}\n");
        write_source("cascade_reserved_child",
            "inherit \"cascade_reserved_base\"; int version(){return 1;}\n");
        parent = load_object("cascade_reserved_base"); remember(parent);
        source = load_object("cascade_reserved_child"); remember(source);
        write_source("cascade_reserved_base", "int version(){return 2;}\n");
        request = submitter.submit("cascade_reserved_base", ([ "cascade": 1 ]));
        error = catch(update_blueprint("cascade_reserved_child"); publish);
        require(stringp(error)
                && strstr(error, "family already has a pending request") >= 0,
                sprintf("cascade reserves every dependent family: %O", error));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 21)
    {
        write_source("cascade_denied", "int version(){return 1;}\n");
        remember(load_object("cascade_denied"));
        privilege_calls = cascade_privilege_calls = 0;
        deny_cascade = 1;
        mixed error = catch(submitter.submit("cascade_denied",
                                             ([ "cascade": 1 ])); publish);
        require(stringp(error) && strstr(error, "privilege denied") >= 0
                && cascade_privilege_calls == 1 && privilege_calls == 0,
                sprintf("cascade approval denial is specific and singular: %O %O %O",
                        error, cascade_privilege_calls, privilege_calls));
        deny_cascade = 0;

        write_source("cascade_changed_base", "int version(){return 1;}\n");
        write_source("cascade_changed_child",
            "inherit \"cascade_changed_base\"; int version(){return 1;}\n");
        write_source("cascade_changed_late",
            "inherit \"cascade_changed_base\"; int version(){return 1;}\n");
        parent = load_object("cascade_changed_base"); remember(parent);
        source = load_object("cascade_changed_child"); remember(source);
        write_source("cascade_changed_base", "int version(){return 2;}\n");
        write_source("cascade_changed_child",
            "inherit \"cascade_changed_base\"; int version(){return 2;}\n");
        change_during_approval = 1;
        request = submitter.submit("cascade_changed_base", ([ "cascade": 1 ]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 22)
    {
        write_source("cascade_gc_base", "int version(){return 1;}\n");
        write_source("cascade_gc_middle",
            "inherit \"cascade_gc_base\"; int version(){return 1;}\n");
        write_source("cascade_gc_leaf",
            "inherit \"cascade_gc_middle\"; int version(){return 1;}\n");
        parent = load_object("cascade_gc_base"); remember(parent);
        source = load_object("cascade_gc_middle"); remember(source);
        target = load_object("cascade_gc_leaf"); remember(target);
        request = submitter.submit("cascade_gc_base", ([ "cascade": 1 ]));
        destruct(parent); parent = 0;
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 23)
    {
        write_source("cascade_completed_base", "int version(){return 1;}\n");
        write_source("cascade_completed_child",
            "inherit \"cascade_completed_base\";"
            "void replace_now(){replace_program(\"cascade_completed_base\");}\n");
        parent = load_object("cascade_completed_base"); remember(parent);
        source = load_object("cascade_completed_child"); remember(source);
        source.replace_now();
        call_out(#'submit_completed_replacement, __ALARM_TIME__ + 1);
    }
    else if (phase == 24)
    {
        write_source("cascade_name_base", "int version(){return 1;}\n");
        write_source("cascade_name_bridge", "int version(){return 1;}\n");
        write_source("cascade_name_leaf",
            "inherit \"cascade_name_bridge\";"
            "int version(){return 1;}"
            "int bridge_version(){return cascade_name_bridge::version();}\n");
        parent = load_object("cascade_name_base"); remember(parent);
        source = load_object("cascade_name_bridge"); remember(source);
        target = load_object("cascade_name_leaf"); remember(target);
        write_source("cascade_name_bridge",
            "inherit \"cascade_name_base\"; int version(){return 2;}\n");
        submit("cascade_name_bridge", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 25)
    {
        write_source("cascade_name_base", "int version(){return 2;}\n");
        write_source("cascade_name_leaf",
            "inherit \"cascade_name_bridge\";"
            "int version(){return 2;}"
            "int bridge_version(){return cascade_name_bridge::version();}\n");
        request = submitter.submit("cascade_name_base", ([ "cascade": 1 ]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 26)
    {
        write_source("cascade_hidden_base", "int version(){return 1;}\n");
        write_source("cascade_hidden_middle", "int version(){return 1;}\n");
        write_source("cascade_hidden_intermediate",
            "inherit \"cascade_hidden_middle\"; int version(){return 1;}\n");
        write_source("cascade_hidden_leaf",
            "inherit \"cascade_hidden_intermediate\";"
            "int version(){return 1;}\n");
        parent = load_object("cascade_hidden_base"); remember(parent);
        source = load_object("cascade_hidden_middle"); remember(source);
        target = load_object("cascade_hidden_leaf"); remember(target);
        object intermediate = find_object("cascade_hidden_intermediate");
        require(!!intermediate,
                "leaf compilation loads the hidden intermediate blueprint");
        destruct(intermediate);
        require(!find_object("cascade_hidden_intermediate"),
                "hidden intermediate has no loaded blueprint");
        write_source("cascade_hidden_middle",
            "inherit \"cascade_hidden_base\"; int version(){return 2;}\n");
        submit("cascade_hidden_middle", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 27)
    {
        write_source("cascade_hidden_base", "int version(){return 2;}\n");
        mixed error = catch(submitter.submit("cascade_hidden_base",
                                             ([ "cascade": 1 ])); publish);
        require(stringp(error)
                && strstr(error, "cascade dependent has no loaded blueprint") >= 0,
                sprintf("cascade finds a hidden inherited-only intermediate: %O",
                        error));
        phase++;
        next_case();
    }
    else if (phase == 28)
    {
        write_source("cascade_cycle_root", "int version(){return 1;}\n");
        write_source("cascade_cycle_parent",
            "inherit \"cascade_cycle_root\"; int version(){return 1;}\n");
        parent = load_object("cascade_cycle_root"); remember(parent);
        source = load_object("cascade_cycle_parent"); remember(source);
        write_source("cascade_cycle_root",
            "inherit \"cascade_cycle_parent\"; int version(){return 2;}\n");
        submit("cascade_cycle_root", ([ "loaded_parents": 1 ]));
    }
    else if (phase == 29)
    {
        write_source("cascade_cycle_root",
            "inherit \"cascade_cycle_parent\"; int version(){return 3;}\n");
        write_source("cascade_cycle_parent",
            "inherit \"cascade_cycle_root\"; int version(){return 2;}\n");
        request = submitter.submit("cascade_cycle_root", ([ "cascade": 1 ]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 30)
    {
        write_source("cascade_order_base", "int version(){return 1;}\n");
        write_source("cascade_order_middle",
            "inherit \"cascade_order_base\"; int version(){return 1;}\n");
        write_source("cascade_order_leaf",
            "inherit \"cascade_order_base\"; int version(){return 1;}\n");
        parent = load_object("cascade_order_base"); remember(parent);
        source = load_object("cascade_order_middle"); remember(source);
        target = load_object("cascade_order_leaf"); remember(target);
        write_source("cascade_order_base", "int version(){return 2;}\n");
        write_source("cascade_order_middle",
            "inherit \"cascade_order_base\"; int version(){return 2;}\n");
        write_source("cascade_order_leaf",
            "inherit \"cascade_order_base\";"
            "inherit \"cascade_order_middle\"; int version(){return 2;}\n");
        request = submitter.submit("cascade_order_base", ([ "cascade": 1 ]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 31)
    {
        write_source("cascade_swapped_base", "int version(){return 1;}\n");
        write_source("cascade_swapped_child",
            "inherit \"cascade_swapped_base\"; int version(){return 1;}\n");
        parent = load_object("cascade_swapped_base"); remember(parent);
        source = load_object("cascade_swapped_child"); remember(source);
#if __EFUN_DEFINED__(swap)
        swap(source, 3);
        require(object_info(source, OI_PROG_SWAPPED),
                "dependent blueprint program is swapped before cascade admission");
#endif
        write_source("cascade_swapped_base", "int version(){return 2;}\n");
        write_source("cascade_swapped_child",
            "inherit \"cascade_swapped_base\"; int version(){return 2;}\n");
        request = submitter.submit("cascade_swapped_base", ([ "cascade": 1 ]));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else if (phase == 32)
    {
#ifdef __BLUEPRINT_UPDATE_TESTING__
        string root_variables = variable_declarations("root_state_", 32);
        string middle_variables = variable_declarations("middle_state_", 32);
        string leaf_variables = variable_declarations("leaf_state_", 32);

        write_source("cascade_budget_base",
            "#pragma strong_types,save_types,init_variables\n"
            + root_variables + "int version(){return 1;}\n");
        write_source("cascade_budget_middle",
            "#pragma strong_types,save_types,init_variables\n"
            "inherit \"cascade_budget_base\";\n"
            + middle_variables + "int version(){return 1;}\n");
        write_source("cascade_budget_leaf",
            "#pragma strong_types,save_types,init_variables\n"
            "inherit \"cascade_budget_middle\";\n"
            + leaf_variables + "int version(){return 1;}\n");
        parent = load_object("cascade_budget_base"); remember(parent);
        source = load_object("cascade_budget_middle"); remember(source);
        target = load_object("cascade_budget_leaf"); remember(target);
        write_source("cascade_budget_base",
            "#pragma strong_types,save_types,init_variables\n"
            + root_variables + "int version(){return 2;}\n");
        write_source("cascade_budget_middle",
            "#pragma strong_types,save_types,init_variables\n"
            "inherit \"cascade_budget_base\";\n"
            + middle_variables + "int version(){return 2;}\n");
        write_source("cascade_budget_leaf",
            "#pragma strong_types,save_types,init_variables\n"
            "inherit \"cascade_budget_middle\";\n"
            + leaf_variables + "int version(){return 2;}\n");
        /* This fixture exercises only work sharing. Byte sharing and scan
         * credit-back remain code-level accounting guarded by no-live-scan
         * invariants.
         */
        write_file("requests-limits", "10000 1000000 9000\n", 1);
        request = submitter.submit("cascade_budget_base", ([ "cascade": 1 ]));
        rm("requests-limits");
        call_out(#'inspect, __ALARM_TIME__ + 1);
#else
        phase++;
        next_case();
#endif
    }
    else if (phase == 33)
    {
        write_source("cascade_cap_root", "int version(){return 1;}\n");
        remember(load_object("cascade_cap_root"));
        for (int i = 0; i < 64; i++)
        {
            string name = sprintf("cascade_cap_%02d", i);
            write_source(name,
                "inherit \"cascade_cap_root\"; int version(){return 1;}\n");
            remember(load_object(name));
        }
        mixed error = catch(submitter.submit("cascade_cap_root",
                                             ([ "cascade": 1 ])); publish);
        require(stringp(error)
                && strstr(error, "cascade program limit exceeded") >= 0,
                sprintf("cascade identifies the configured program cap: %O",
                        error));
        msg("BLUEPRINT_CASCADE: %d checks passed.\n", checks);
        cleanup();
        shutdown(0);
    }
}

void cleanup()
{
    remove_call_out(#'inspect);
    remove_call_out(#'submit_replacement);
    remove_call_out(#'submit_completed_replacement);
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
    rm("requests-limits");
}

void run_test()
{
    mixed error;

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
    error = catch(update_blueprint("cascade_options", 0,
                                   ([ "cascade": "yes" ])); publish);
    require(stringp(error)
            && strstr(error, "cascade option must be zero or one") >= 0,
            sprintf("cascade requires an integer: %O", error));
    error = catch(update_blueprint("cascade_options", 0,
                                   ([ "cascade": 2 ])); publish);
    require(stringp(error)
            && strstr(error, "cascade option must be zero or one") >= 0,
            sprintf("cascade accepts only zero or one: %O", error));
    error = catch(update_blueprint("cascade_options", ({}),
                                   ([ "cascade": 1 ])); publish);
    require(stringp(error) && strstr(error, "cascade targets must be zero") >= 0,
            sprintf("cascade requires targets zero: %O", error));
    error = catch(update_blueprint(source, 0, ([ "cascade": 1 ])); publish);
    require(stringp(error) && strstr(error, "options require a string source") >= 0,
            sprintf("cascade requires a string source: %O", error));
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
    write_source("cascade_zero_cascade", "int value(){return 1;}\n");
    remember(load_object("cascade_zero_cascade"));
    privilege_calls = cascade_privilege_calls = 0;
    cascade_zero_request = submitter.submit("cascade_zero_cascade",
                                            ([ "cascade": 0 ]));
    require(privilege_calls == 1 && cascade_privilege_calls == 0
            && privilege_who == submitter
            && privilege_source == "cascade_zero_cascade"
            && privilege_targets == 0,
            "cascade zero preserves legacy admission and privilege arguments");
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
