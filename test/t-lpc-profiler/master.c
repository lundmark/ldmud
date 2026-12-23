#define OWN_PRIVILEGE_VIOLATION
#define OWN_RUNTIME_WARNING

#include "/sys/configuration.h"
#include "/inc/base.inc"
#include "/inc/gc.inc"

int checks;
int allow_profiler = 1;
int update_request;
object update_target;
mapping function_snapshot;
coroutine nested_coroutine;
int profiler_warning_action;
int profiler_warning_count;

void start_reload_test();
void start_function_reload_test();
void start_function_replace_test();
void start_function_update_test();
void exact_report_helper();

void require(int condition, string description)
{
    checks++;
    if (!condition)
        raise_error("LPC profiler: " + description + "\n");
}

int privilege_violation(string operation, mixed who, mixed arg, mixed arg2)
{
    if (operation == "lpc_profiler")
        return allow_profiler;
    return 1;
}

int query_allow_shadow(object victim)
{
    return 1;
}

void runtime_warning(string message, string current, string program,
                     int line, int inside_catch)
{
    profiler_warning_count++;
    if (profiler_warning_action == 1)
        lpc_profiler("reset");
    else if (profiler_warning_action == 2)
    {
        lpc_profiler("stop");
        lpc_profiler("start", ([
            "mode": "functions",
            "reset": 0,
            "targets": ({ ({ "rtt_target", "target" }) })
        ]));
    }
}

string get_simul_efun()
{
    load_object("/sefun");
    return "/sefun";
}

int burn(int count)
{
    int value = 3;

    for (int i = 0; i < count; i++)
        value = (value * 33 + i) & 0x7fffffff;
    return value;
}

void burn_cpu(int milliseconds)
{
    int started = rusage()[0];

    while (rusage()[0] - started < milliseconds)
        burn(10000);
}

int graph_c(int milliseconds)
{
    burn_cpu(milliseconds);
    return 0;
}

int graph_b(int milliseconds)
{
    return graph_c(milliseconds);
}

int graph_a(int milliseconds)
{
    return graph_b(milliseconds);
}

int recurse(int depth, int milliseconds)
{
    int started;
    int value;

    if (depth)
        return recurse(depth - 1, milliseconds);
    started = rusage()[0];
    while (rusage()[0] - started < milliseconds)
        value = burn(10000);
    return value;
}

int alternate_path(int milliseconds)
{
    burn_cpu(milliseconds);
    return 0;
}

int closure_leaf(int milliseconds)
{
    burn_cpu(milliseconds);
    return 0;
}

int resume_burn(int milliseconds)
{
    burn_cpu(milliseconds);
    return 0;
}

int filter_callback(int value)
{
    burn_cpu(10);
    return 1;
}

async void coroutine_leaf(int milliseconds)
{
    burn_cpu(milliseconds);
    yield();
    resume_burn(milliseconds);
}

async void coroutine_awaiter(coroutine child)
{
    await(child);
}

int exact_leaf(int milliseconds)
{
    burn_cpu(milliseconds);
    return 1;
}

int exact_unprofiled(int milliseconds)
{
    burn_cpu(milliseconds);
    return 1;
}

int exact_parent(int milliseconds)
{
    exact_leaf(milliseconds);
    exact_unprofiled(milliseconds);
    return 1;
}

int exact_closure(int milliseconds)
{
    burn_cpu(milliseconds);
    return 1;
}

int exact_recurse(int depth, int milliseconds)
{
    if (depth)
        return exact_recurse(depth - 1, milliseconds);
    burn_cpu(milliseconds);
    return 1;
}

void exact_error(int milliseconds)
{
    burn_cpu(milliseconds);
    raise_error("function profiler unwind\n");
}

async void exact_coroutine(int milliseconds)
{
    burn_cpu(milliseconds);
    yield();
    burn_cpu(milliseconds);
}

int exact_default_value()
{
    return 1;
}

async void exact_default_coroutine(int milliseconds = exact_default_value())
{
    burn_cpu(milliseconds);
}

async void exact_awaited(int milliseconds)
{
    burn_cpu(milliseconds);
}

async void exact_awaiter(coroutine child)
{
    await(child);
}

async void exact_abort(int milliseconds)
{
    burn_cpu(milliseconds);
    yield();
    burn_cpu(milliseconds);
    raise_error("function profiler coroutine abort\n");
}

async void exact_catch_coroutine(int milliseconds)
{
    catch(exact_unprofiled(milliseconds); publish);
}

async void exact_nested_coroutine(int make_child, int milliseconds)
{
    if (make_child)
        nested_coroutine = exact_nested_coroutine(0, milliseconds);
    burn_cpu(milliseconds);
    yield();
    burn_cpu(milliseconds);
}

void exact_report_running(int milliseconds)
{
    exact_report_helper();
    burn_cpu(milliseconds);
}

void exact_report_helper()
{
    function_snapshot = lpc_profiler("report");
}

void exact_stop_running(int milliseconds)
{
    function_snapshot = lpc_profiler("stop");
    burn_cpu(milliseconds);
}

void exact_start_running(int milliseconds)
{
    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_start_running })
    ]));
    burn_cpu(milliseconds);
}

void exact_reset_running(int milliseconds)
{
    lpc_profiler("reset");
    burn_cpu(milliseconds);
}

async void exact_stop_coroutine(int milliseconds)
{
    burn_cpu(milliseconds);
    function_snapshot = lpc_profiler("stop");
    burn_cpu(milliseconds);
}

mapping find_function(mapping report, string function_name, string kind)
{
    foreach (mapping row: report["functions"])
        if (row["function"] == function_name && row["kind"] == kind)
            return row;
    return 0;
}

int count_functions(mapping report, string function_name)
{
    int count;

    foreach (mapping row: report["functions"])
        if (row["function"] == function_name)
            count++;
    return count;
}

int index_of_frame(mapping *frames, string function_name)
{
    for (int i = 0; i < sizeof(frames); i++)
        if (frames[i]["function"] == function_name)
            return i;
    return -1;
}

int has_ordered_graph(mapping report)
{
    foreach (mapping stack: report["stacks"])
    {
        int a = index_of_frame(stack["frames"], "graph_a");
        int b = index_of_frame(stack["frames"], "graph_b");
        int c = index_of_frame(stack["frames"], "graph_c");

        if (a >= 0 && b > a && c > b)
            return 1;
    }
    return 0;
}

int has_ordered_pair(mapping report, string caller, string callee)
{
    foreach (mapping stack: report["stacks"])
    {
        int outer = index_of_frame(stack["frames"], caller);
        int inner = index_of_frame(stack["frames"], callee);

        if (outer >= 0 && inner > outer)
            return 1;
    }
    return 0;
}

int has_adjacent_duplicate_efun(mapping report)
{
    foreach (mapping stack: report["stacks"])
        for (int i = 1; i < sizeof(stack["frames"]); i++)
            if (stack["frames"][i-1]["kind"] == "efun"
             && stack["frames"][i]["kind"] == "efun"
             && stack["frames"][i-1]["function"]
                  == stack["frames"][i]["function"])
                return 1;
    return 0;
}

int stack_samples_with(mapping report, string function_name)
{
    int samples;

    foreach (mapping stack: report["stacks"])
        if (index_of_frame(stack["frames"], function_name) >= 0)
            samples += stack["samples"];
    return samples;
}

int has_stack_without(mapping report, string included, string excluded)
{
    foreach (mapping stack: report["stacks"])
        if (index_of_frame(stack["frames"], included) >= 0
         && index_of_frame(stack["frames"], excluded) < 0)
            return 1;
    return 0;
}

int has_exact_stack(mapping report, string *functions)
{
    foreach (mapping stack: report["stacks"])
    {
        mapping *frames = stack["frames"];
        int matches = sizeof(frames) == sizeof(functions);

        for (int i = 0; matches && i < sizeof(frames); i++)
            matches = frames[i]["function"] == functions[i];
        if (matches)
            return 1;
    }
    return 0;
}

int stacks_have_at_most(mapping report, string function_name, int limit)
{
    foreach (mapping stack: report["stacks"])
    {
        int count;

        foreach (mapping frame: stack["frames"])
            if (frame["function"] == function_name)
                count++;
        if (count > limit)
            return 0;
    }
    return 1;
}

int distinct_program_ids(mapping report, string program)
{
    int *ids = ({});

    foreach (mapping row: report["functions"])
        if (row["program"] == program && member(ids, row["program_id"]) < 0)
            ids += ({ row["program_id"] });
    return sizeof(ids);
}

void check_lifecycle()
{
    object client = load_object("client");
    mapping state = lpc_profiler("status");

    require(!state["active"] && state["mode"] == "none",
            "initial status is inactive");
    allow_profiler = 0;
    require(catch(client->invoke_without_options("status"); publish),
            "denied privilege raises an error");
    allow_profiler = 1;
    require(mappingp(client->invoke_without_options("status")),
            "allowed privilege returns status");
    require(catch(client->invoke("start", 1); publish),
            "non-mapping options are rejected");
    require(catch(lpc_profiler("unknown"); publish),
            "unknown action is rejected");
    require(catch(lpc_profiler("start", (["extra": 1])); publish),
            "unknown option is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions"])); publish),
            "functions mode requires targets");
    require(catch(lpc_profiler("start", (["mode": "sample\0" + "x"])); publish),
            "mode comparison includes embedded null bytes");
    require(catch(lpc_profiler("start", (["interval": 99])); publish),
            "short interval is rejected");
    require(catch(lpc_profiler("start", (["interval": 10000001])); publish),
            "large interval is rejected");
    require(catch(lpc_profiler("start", (["max_depth": 0])); publish),
            "zero max_depth is rejected");
    require(catch(lpc_profiler("start", (["max_depth": 1000000000])); publish),
            "large max_depth is rejected");
    require(catch(lpc_profiler("start", (["max_stacks": 0])); publish),
            "zero max_stacks is rejected");
    require(catch(lpc_profiler("start", (["max_stacks": 65537])); publish),
            "large max_stacks is rejected");
    require(catch(lpc_profiler("start", (["mode": "sample"; 1])); publish),
            "wide options mapping is rejected");
    require(catch(lpc_profiler("start", (["reset": "yes"])); publish),
            "non-integer reset is rejected");

    state = lpc_profiler("start", (["interval": 100]));
    require(state["active"] && state["mode"] == "sample"
            && state["interval"] == 100,
            "start returns configured status");
    burn(100000);
    state = lpc_profiler("reset");
    require(state["active"] && !state["samples"],
            "reset while active clears counters and remains active");
    require(lpc_profiler("report")["active"],
            "report while active leaves sampling active");
    require(catch(lpc_profiler("start"); publish),
            "starting twice is rejected");
    require(catch(lpc_profiler("report", (["extra": 1])); publish),
            "report rejects options");
    require(mappingp(lpc_profiler("stop")), "stop returns a report");
    require(!lpc_profiler("status")["active"], "stop is inactive");
    require(mappingp(lpc_profiler("stop")), "stop is idempotent");
    state = lpc_profiler("reset");
    require(!state["samples"] && !state["dropped_samples"],
            "reset clears counters");
}

void check_function_mode()
{
    object doomed = clone_object("client");
    closure stale = symbol_function("invoke_without_options", doomed);
    closure chosen = #'exact_closure;
    coroutine cr;
    coroutine child;
    coroutine outer;
    mapping report;
    mapping row;
    mapping state;
    mixed error;

    destruct(doomed);
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({})])); publish),
            "empty function target list is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ #'upper_case })])); publish),
            "efun target closure is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ lambda(0, 1) })])); publish),
            "lambda target closure is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ #'checks })])); publish),
            "identifier target closure is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ stale })])); publish),
            "destructed-object target closure is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ ({ "", "x" }) })])); publish),
            "empty target program is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ ({ "master\0" + "x", "x" }) })])); publish),
            "null byte in target program is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ ({ "master", "" }) })])); publish),
            "empty target function is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                    "targets": ({ ({ "master", "x\0" + "y" }) })])); publish),
            "null byte in target function is rejected");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "interval": 100,
                                          "targets": ({ #'exact_leaf })])); publish),
            "sampling options are rejected in functions mode");
    require(catch(lpc_profiler("start", (["mode": "sample",
                                          "targets": ({ #'exact_leaf })])); publish),
            "function targets are rejected in sample mode");

    state = lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({
            #'exact_leaf,
            ({ "/master", "exact_leaf" }),
            ({ this_object(), "exact_parent" }),
            chosen,
            symbol_function("exact_recurse", this_object()),
            ({ "master", "exact_error" }),
            ({ "master.c", "exact_coroutine" }),
            ({ "master", "exact_awaited" }),
            ({ "master", "exact_awaiter" }),
            ({ "master", "exact_abort" }),
            ({ "master", "exact_catch_coroutine" }),
            ({ "driver_apply", "hidden" }),
            ({ "driver_apply", "create" })
        })
    ]));
    require(state["active"] && state["mode"] == "functions"
            && state["targets"] == 12,
            "function targets are canonicalized and deduplicated");
    require(catch(lpc_profiler("start", (["mode": "functions",
                                          "targets": ({ #'exact_leaf })])); publish),
            "starting active function profiler is rejected");

    exact_parent(3);
    call_other(this_object(), "exact_parent", 3);
    exact_leaf(1);
    funcall(stale);
    funcall(chosen, 3);
    apply(chosen, ({ 3 }));
    exact_recurse(4, 3);
    error = catch(exact_error(3); publish);
    require(error, "profiled error is caught");
    exact_parent(3);
    set_driver_hook(H_CREATE_OB, "create");
    object driver_target = load_object("driver_apply");
    set_driver_hook(H_CREATE_OB, 0);
    call_other(driver_target, "hidden");

    cr = exact_coroutine(1);
    call_coroutine(cr);
    burn_cpu(30);
    call_coroutine(cr);

    child = exact_awaited(3);
    outer = exact_awaiter(child);
    call_coroutine(outer);

    child = exact_abort(3);
    outer = exact_awaiter(child);
    call_coroutine(outer);
    error = catch(call_coroutine(outer); publish);
    require(error, "profiled awaited coroutine error is caught");

    cr = exact_catch_coroutine(3);
    call_coroutine(cr);

    report = lpc_profiler("stop");
    require(!report["active"] && report["mode"] == "functions",
            "function stop returns an inactive function report");
    require(sizeof(report["functions"]) == 11,
            "function report contains one row per reached target");
    row = find_function(report, "exact_parent", "lfun");
    require(row && row["calls"] == 3 && row["inclusive_us"] > 0
            && row["exclusive_us"] < row["inclusive_us"],
            "direct and call_other calls have exact parent timing");
    mapping leaf = find_function(report, "exact_leaf", "lfun");
    require(leaf && leaf["calls"] == 4
            && row["inclusive_us"] >= leaf["inclusive_us"]
            && row["inclusive_us"] - row["exclusive_us"]
               >= leaf["inclusive_us"],
            "profiled child has exact calls and inclusive timing");
    row = find_function(report, "exact_closure", "lfun");
    require(row && row["calls"] == 2,
            "funcall and apply lfun closures are counted");
    row = find_function(report, "exact_recurse", "lfun");
    require(row && row["calls"] == 5 && row["inclusive_us"] > 0
            && row["inclusive_us"] < leaf["inclusive_us"],
            "recursion calls are exact and inclusive time is not doubled");
    row = find_function(report, "exact_error", "lfun");
    require(row && row["calls"] == 1 && row["inclusive_us"] > 0,
            "caught error unwinding records the target");
    row = find_function(report, "exact_coroutine", "coroutine");
    require(row && row["calls"] == 1 && row["inclusive_us"] > 0
            && row["inclusive_us"] < leaf["inclusive_us"],
            "coroutine suspension is excluded and invocation counted once");
    row = find_function(report, "exact_awaited", "coroutine");
    require(row && row["calls"] == 1 && row["inclusive_us"] > 0,
            "awaited coroutine is recorded");
    row = find_function(report, "exact_awaiter", "coroutine");
    require(row && row["calls"] == 2,
            "awaiting coroutine is counted once across await");
    row = find_function(report, "exact_abort", "coroutine");
    require(row && row["calls"] == 1 && row["inclusive_us"] > 0,
            "aborted coroutine is recorded and cleaned up");
    row = find_function(report, "exact_catch_coroutine", "coroutine");
    require(row && row["calls"] == 1
            && count_functions(report, "exact_catch_coroutine") == 1,
            "catch in a coroutine does not create a phantom lfun row");
    require(!find_function(report, "hidden", "lfun"),
            "rejected call_other to a static target is not counted");
    row = find_function(report, "create", "lfun");
    require(row && row["program"] == "driver_apply.c"
            && row["calls"] == 1 && row["inclusive_us"] > 0,
            "driver create apply is recorded");
    destruct(driver_target);
    for (int i = 1; i < sizeof(report["functions"]); i++)
        require(report["functions"][i-1]["inclusive_us"]
                >= report["functions"][i]["inclusive_us"],
                "function report is sorted by inclusive time");

    lpc_profiler("start", (["mode": "functions",
                            "targets": ({ #'exact_leaf })]));
    exact_leaf(1);
    lpc_profiler("stop");
    lpc_profiler("start", (["mode": "functions", "reset": 0,
                            "targets": ({ ({ "master", "exact_leaf" }) })]));
    exact_leaf(1);
    report = lpc_profiler("stop");
    row = find_function(report, "exact_leaf", "lfun");
    require(row && row["calls"] == 2,
            "reset zero accumulates with the same canonical targets");
    require(catch(lpc_profiler("start", ([
                "mode": "functions", "reset": 0,
                "targets": ({ #'exact_parent })])); publish),
            "reset zero rejects a target change");
    require(catch(lpc_profiler("start", (["mode": "sample",
                                          "reset": 0])); publish),
            "reset zero rejects a profiler mode change");
    state = lpc_profiler("reset");
    require(state["mode"] == "functions" && !state["active"]
            && !state["elapsed_us"],
            "function reset preserves configuration and clears time");
}

void check_function_edges()
{
    object inherited = load_object("replacement_target");
    object rtt_target = load_object("rtt_target");
    object shadow_ob;
    object unloaded;
    closure inherited_closure;
    coroutine cr;
    coroutine outer;
    mapping before;
    mapping report;
    mapping row;
    mapping state;
    int calls;
    int inclusive;

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ ({ inherited, "replacement_burn" }) })
    ]));
    inherited->before_replace(2);
    report = lpc_profiler("stop");
    row = find_function(report, "replacement_burn", "lfun");
    require(row && row["program"] == "replacement_base.c"
            && row["calls"] == 1,
            "object target resolves an inherited function");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ ({ "replacement_target", "replacement_burn" }) })
    ]));
    inherited->before_replace(2);
    report = lpc_profiler("stop");
    row = find_function(report, "replacement_burn", "lfun");
    require(row && row["program"] == "replacement_base.c"
            && row["calls"] == 1,
            "loaded string target resolves an inherited function");

    inherited_closure = symbol_function("replacement_burn", inherited);
    state = lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({
            ({ inherited, "replacement_burn" }),
            ({ "replacement_target", "replacement_burn" }),
            inherited_closure,
            ({ "replacement_base", "replacement_burn" })
        })
    ]));
    inherited->before_replace(2);
    report = lpc_profiler("stop");
    row = find_function(report, "replacement_burn", "lfun");
    require(state["targets"] == 1 && row
            && row["program"] == "replacement_base.c"
            && row["calls"] == 1,
            "inherited target forms deduplicate by defining program");

    shadow_ob = clone_object("profiler_shadow");
    require(shadow_ob->start(inherited), "profiler target can be shadowed");
    inherited_closure = symbol_function("replacement_burn", inherited);
    state = lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({
            ({ inherited, "replacement_burn" }),
            inherited_closure
        })
    ]));
    inherited->replacement_burn(2);
    funcall(inherited_closure, 2);
    report = lpc_profiler("stop");
    row = find_function(report, "replacement_burn", "lfun");
    require(state["targets"] == 1 && row
            && row["program"] == "replacement_base.c"
            && row["calls"] == 1,
            "object target follows symbol_function across a shadow");
    destruct(shadow_ob);
    destruct(inherited);

    state = lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ ({ "unloaded_target", "profile" }) })
    ]));
    unloaded = load_object("unloaded_target");
    unloaded->profile(2);
    report = lpc_profiler("stop");
    row = find_function(report, "profile", "lfun");
    require(state["targets"] == 1 && row
            && row["program"] == "unloaded_target.c"
            && row["calls"] == 1,
            "unloaded string target retains its canonical identity");
    destruct(unloaded);

    exact_start_running(2);
    report = lpc_profiler("stop");
    require(!find_function(report, "exact_start_running", "lfun"),
            "invocation active at profiler start is ignored");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_reset_running })
    ]));
    exact_reset_running(2);
    report = lpc_profiler("stop");
    require(!find_function(report, "exact_reset_running", "lfun"),
            "invocation active at profiler reset is ignored");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_report_running })
    ]));
    exact_report_running(2);
    require(!find_function(function_snapshot, "exact_report_running", "lfun"),
            "active invocation is omitted from a running report");
    report = lpc_profiler("stop");
    row = find_function(report, "exact_report_running", "lfun");
    require(row && row["calls"] == 1 && row["inclusive_us"] > 0,
            "active invocation is recorded when it returns");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_default_coroutine })
    ]));
    cr = exact_default_coroutine();
    report = lpc_profiler("stop");
    row = find_function(report, "exact_default_coroutine", "coroutine");
    require(row && row["calls"] == 1
            && count_functions(report, "exact_default_coroutine") == 1,
            "coroutine default argument keeps coroutine classification");
    cr = 0;

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ ({ "rtt_target", "target" }) })
    ]));
    profiler_warning_count = 0;
    profiler_warning_action = 1;
    call_other(rtt_target, "target", 2.0);
    profiler_warning_action = 0;
    rtt_target->target(2);
    report = lpc_profiler("stop");
    row = find_function(report, "target", "lfun");
    /* This reset path also guards the saved row pointer under memory tools. */
    require(profiler_warning_count == 1 && row && row["calls"] == 1
            && row["inclusive_us"] > 0 && sizeof(report["functions"]) == 1,
            "runtime warning reset invalidates saved profiler frames");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ ({ "rtt_target", "target" }) })
    ]));
    profiler_warning_count = 0;
    profiler_warning_action = 2;
    call_other(rtt_target, "target", 2.0);
    profiler_warning_action = 0;
    rtt_target->target(2);
    report = lpc_profiler("stop");
    row = find_function(report, "target", "lfun");
    require(profiler_warning_count == 1 && row && row["calls"] == 1
            && row["inclusive_us"] > 0,
            "runtime warning restart invalidates saved profiler rows");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_stop_running })
    ]));
    exact_stop_running(2);
    row = find_function(function_snapshot, "exact_stop_running", "lfun");
    require(row && row["calls"] == 1,
            "running lfun is finalized once at stop");
    calls = row["calls"];
    inclusive = row["inclusive_us"];
    report = lpc_profiler("report");
    row = find_function(report, "exact_stop_running", "lfun");
    require(row && row["calls"] == calls
            && row["inclusive_us"] == inclusive,
            "stopped lfun report remains unchanged after return");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_coroutine })
    ]));
    cr = exact_coroutine(2);
    call_coroutine(cr);
    before = lpc_profiler("report");
    row = find_function(before, "exact_coroutine", "coroutine");
    require(row && row["calls"] == 1 && row["inclusive_us"] > 0,
            "suspended coroutine report has one call with timing");
    calls = row["calls"];
    inclusive = row["inclusive_us"];
    cr = 0;
    report = lpc_profiler("report");
    row = find_function(report, "exact_coroutine", "coroutine");
    require(row && row["calls"] == calls
            && row["inclusive_us"] == inclusive,
            "freeing unfinished coroutine does not change its row");
    lpc_profiler("stop");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_coroutine })
    ]));
    cr = exact_coroutine(2);
    call_coroutine(cr);
    report = lpc_profiler("stop");
    row = find_function(report, "exact_coroutine", "coroutine");
    calls = row["calls"];
    inclusive = row["inclusive_us"];
    cr = 0;
    report = lpc_profiler("report");
    row = find_function(report, "exact_coroutine", "coroutine");
    require(row && row["calls"] == calls
            && row["inclusive_us"] == inclusive,
            "freeing suspended coroutine cannot mutate stopped report");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_stop_coroutine })
    ]));
    cr = exact_stop_coroutine(2);
    call_coroutine(cr);
    row = find_function(function_snapshot, "exact_stop_coroutine",
                        "coroutine");
    require(row && row["calls"] == 1 && row["inclusive_us"] > 0,
            "running coroutine is finalized once at stop");
    calls = row["calls"];
    inclusive = row["inclusive_us"];
    cr = 0;
    report = lpc_profiler("report");
    row = find_function(report, "exact_stop_coroutine", "coroutine");
    require(row && row["calls"] == calls
            && row["inclusive_us"] == inclusive,
            "stopped coroutine report remains unchanged after finish");

    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ #'exact_nested_coroutine })
    ]));
    outer = exact_nested_coroutine(1, 2);
    call_coroutine(outer);
    call_coroutine(outer);
    before = lpc_profiler("report");
    row = find_function(before, "exact_nested_coroutine", "coroutine");
    inclusive = row["inclusive_us"];
    call_coroutine(nested_coroutine);
    report = lpc_profiler("report");
    row = find_function(report, "exact_nested_coroutine", "coroutine");
    require(row && row["inclusive_us"] > inclusive,
            "coroutine recursion is recomputed when resumed elsewhere");
    call_coroutine(nested_coroutine);
    nested_coroutine = 0;
    lpc_profiler("stop");
}

void check_sampling()
{
    string payload = "profile";
    closure lambda_closure = lambda(({'count}), ({#'closure_leaf, 'count}));
    coroutine inner;
    coroutine outer;
    mapping report;
    mapping row;
    int started;

    for (int i = 0; i < 15; i++)
        payload += payload;
    lpc_profiler("start", (["interval": 100, "max_depth": 64,
                            "max_stacks": 4096]));
    graph_a(50);
    recurse(4, 50);
    funcall(#'closure_leaf, 50);
    funcall(lambda_closure, 50);
    started = rusage()[0];
    while (rusage()[0] - started < 50)
        upper_case(payload);
    started = rusage()[0];
    while (rusage()[0] - started < 50)
        funcall(#'upper_case, payload);
    funcall(#'filter, allocate(8), #'filter_callback);
    funcall(load_object("sefun_client")->profile_sefun_closure(), 50);
    inner = coroutine_leaf(50);
    call_coroutine(inner);
    call_coroutine(inner);
    inner = coroutine_leaf(50);
    outer = coroutine_awaiter(inner);
    call_coroutine(outer);
    call_coroutine(outer);
    report = lpc_profiler("stop");

    require(report["samples"] > 0, "busy graph records samples");
    require(sizeof(report["functions"]) > 0, "report has functions");
    require(sizeof(report["stacks"]) > 0, "report has stacks");
    require(has_ordered_graph(report), "stacks are caller-to-callee");
    require(stacks_have_at_most(report, "run_test", 1),
            "catch pseudo-frames are omitted");
    row = find_function(report, "burn", "lfun");
    require(row && row["self_samples"] > 0 && row["total_samples"] > 0,
            "leaf lfun has self and total samples");
    row = find_function(report, "graph_a", "lfun");
    require(row && row["total_samples"] > 0,
            "caller has inclusive samples");
    row = find_function(report, "recurse", "lfun");
    require(row && row["total_samples"]
                   == stack_samples_with(report, "recurse"),
            "recursive total is deduplicated per stack");
    require(find_function(report, "<lambda>", "lambda") != 0,
            "lambda closure is attributed");
    require(find_function(report, "upper_case", "efun") != 0,
            "executing efun is attributed");
    require(!has_adjacent_duplicate_efun(report),
            "efun closures are represented by one frame");
    require(find_function(report, "<simul_efun>", "sefun") != 0,
            "simul-efun execution is attributed");
    require(has_ordered_pair(report, "filter", "filter_callback"),
            "efun closure frame precedes its callback");
    require(find_function(report, "coroutine_leaf", "coroutine") != 0,
            "coroutine is attributed");
    require(has_ordered_pair(report, "coroutine_awaiter", "coroutine_leaf"),
            "awaiting coroutine chain is ordered");
    require(has_ordered_pair(report, "coroutine_leaf", "resume_burn"),
            "resumed coroutine work is attributed");

    int previous_samples = report["samples"];
    lpc_profiler("start", (["interval": 100, "reset": 0]));
    burn_cpu(50);
    report = lpc_profiler("stop");
    require(report["samples"] > previous_samples,
            "reset zero continues accumulating samples");
}

void check_caps()
{
    mapping report;
    mapping row;

    lpc_profiler("start", (["interval": 100, "max_depth": 2]));
    recurse(8, 50);
    report = lpc_profiler("stop");
    foreach (mapping stack: report["stacks"])
        require(sizeof(stack["frames"]) <= 2, "max_depth caps every stack");
    row = find_function(report, "burn", "lfun");
    require(row && row["self_samples"] > 0,
            "max_depth retains the sampled leaf");
    require(has_exact_stack(report, ({ "recurse", "burn" })),
            "max_depth retains the two frames nearest the leaf");

    lpc_profiler("start", (["interval": 100, "max_stacks": 1]));
    graph_a(50);
    alternate_path(50);
    report = lpc_profiler("stop");
    require(sizeof(report["stacks"]) == 1, "max_stacks caps stack count");
    require(report["dropped_samples"] > 0, "max_stacks counts dropped samples");
}

void long_timer_after_sampling()
{
    burn_cpu(50);
    configure_driver(DC_LONG_EXEC_TIME, 0);
    require(1, "long-execution timer survives after sampling");
    start_reload_test();
}

void long_timer_during_sampling()
{
    lpc_profiler("start", (["interval": 100]));
    burn_cpu(50);
    lpc_profiler("stop");
    require(1, "long-execution timer survives during sampling");
    call_out(#'long_timer_after_sampling, __ALARM_TIME__ + 1);
}

void long_timer_before_sampling()
{
    burn_cpu(50);
    require(1, "long-execution timer works before sampling");
    call_out(#'long_timer_during_sampling, __ALARM_TIME__ + 1);
}

void start_long_timer_test()
{
    configure_driver(DC_LONG_EXEC_TIME, 1000);
    call_out(#'long_timer_before_sampling, __ALARM_TIME__ + 1);
}

void finish_after_gc(int failed)
{
    rm("profile_reload_runtime.c");
    rm("profile_update_runtime.c");
    rm("profile_function_reload.c");
    rm("profile_function_update.c");
    msg("LPC_PROFILER: %d checks passed.\n", checks);
    shutdown(failed);
}

void check_update_result()
{
#ifdef __BLUEPRINT_UPDATE__
    mapping outcome = update_blueprint_result(update_request);

    if (outcome["status"] == "pending")
    {
        call_out(#'check_update_result, __ALARM_TIME__ + 1);
        return;
    }
    require(outcome["status"] == "completed", "update_blueprint completes");
    update_target->profile(50);
    mapping report = lpc_profiler("stop");
    require(distinct_program_ids(report, "profile_update_runtime.c") >= 2,
            "update_blueprint versions have distinct program_id values");
    destruct(update_target);
    update_target = 0;
    rm("profile_update_runtime.c");
#endif
    start_function_reload_test();
}

void start_update_test()
{
#ifdef __BLUEPRINT_UPDATE__
    write_file("profile_update_runtime.c",
               "int profile(int n){int v=1;int s=rusage()[0];while(rusage()[0]-s<n)for(int i=0;i<10000;i++)v=(v*17+i)&0x7fffffff;return v;}\n");
    update_target = load_object("profile_update_runtime");
    lpc_profiler("start", (["interval": 100]));
    update_target->profile(50);
    rm("profile_update_runtime.c");
    write_file("profile_update_runtime.c",
               "int profile(int n){int v=2;int s=rusage()[0];while(rusage()[0]-s<n)for(int i=0;i<10000;i++)v=(v*33+i)&0x7fffffff;return v;}\n");
    update_request = update_blueprint("profile_update_runtime", ({ update_target }));
    call_out(#'check_update_result, __ALARM_TIME__ + 1);
#else
    start_gc(#'finish_after_gc);
#endif
}

void check_function_update_result()
{
#ifdef __BLUEPRINT_UPDATE__
    mapping outcome = update_blueprint_result(update_request);

    if (outcome["status"] == "pending")
    {
        call_out(#'check_function_update_result, __ALARM_TIME__ + 1);
        return;
    }
    require(outcome["status"] == "completed",
            "function-mode update_blueprint completes");
    update_target->profile(3);
    mapping report = lpc_profiler("stop");
    require(distinct_program_ids(report, "profile_function_update.c") >= 2,
            "function mode records update_blueprint program versions");
    destruct(update_target);
    update_target = 0;
    rm("profile_function_update.c");
#endif
    start_gc(#'finish_after_gc);
}

void start_function_update_test()
{
#ifdef __BLUEPRINT_UPDATE__
    write_file("profile_function_update.c",
               "int profile(int n){int v=1;int s=rusage()[0];while(rusage()[0]-s<n)for(int i=0;i<10000;i++)v=(v*17+i)&0x7fffffff;return v;}\n");
    update_target = load_object("profile_function_update");
    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ ({ "/profile_function_update", "profile" }) })
    ]));
    update_target->profile(3);
    rm("profile_function_update.c");
    write_file("profile_function_update.c",
               "int profile(int n){int v=2;int s=rusage()[0];while(rusage()[0]-s<n)for(int i=0;i<10000;i++)v=(v*33+i)&0x7fffffff;return v;}\n");
    update_request = update_blueprint("profile_function_update",
                                      ({ update_target }));
    call_out(#'check_function_update_result, __ALARM_TIME__ + 1);
#else
    start_gc(#'finish_after_gc);
#endif
}

void start_function_replace_test()
{
    object replacement = load_object("replacement_target");
    closure replacement_closure =
        symbol_function("replacement_burn", replacement);
    mapping state;

    state = lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({
            ({ replacement, "replacement_burn" }),
            ({ "replacement_target", "replacement_burn" }),
            replacement_closure,
            ({ "replacement_base", "replacement_burn" })
        })
    ]));
    require(state["targets"] == 1,
            "replace_program target forms use one defining program");
    replacement->before_replace(3);
    replacement->replace_now();
    call_out(function void()
    {
        mapping report;
        mapping row;

        replacement->replacement_burn(3);
        report = lpc_profiler("stop");
        row = find_function(report, "replacement_burn", "lfun");
        require(row && row["program"] == "replacement_base.c"
                && row["calls"] == 2,
                "function target survives replace_program");
        destruct(replacement);
        start_function_update_test();
    }, __ALARM_TIME__ + 1);
}

void function_reload_second_generation()
{
    object second = load_object("profile_function_reload");
    mapping report;

    second->profile(3);
    report = lpc_profiler("stop");
    require(distinct_program_ids(report, "profile_function_reload.c") >= 2,
            "function target survives destruct and reload");
    destruct(second);
    rm("profile_function_reload.c");
    start_function_replace_test();
}

void start_function_reload_test()
{
    object first;

    write_file("profile_function_reload.c",
               "int profile(int n){int v=1;int s=rusage()[0];while(rusage()[0]-s<n)for(int i=0;i<10000;i++)v=(v*33+i)&0x7fffffff;return v;}\n");
    first = load_object("profile_function_reload");
    lpc_profiler("start", ([
        "mode": "functions",
        "targets": ({ ({ "/profile_function_reload.c", "profile" }) })
    ]));
    first->profile(3);
    destruct(first);
    call_out(#'function_reload_second_generation, __ALARM_TIME__ + 1);
}

void reload_second_generation()
{
    object second = load_object("profile_reload_runtime");
    mapping report;
    object replacement;

    second->profile(50);
    report = lpc_profiler("stop");
    require(distinct_program_ids(report, "profile_reload_runtime.c") >= 2,
            "destruct and reload has distinct program_id values");
    destruct(second);
    rm("profile_reload_runtime.c");

    replacement = load_object("replacement_target");
    lpc_profiler("start", (["interval": 100]));
    replacement->before_replace(50);
    replacement->replace_now();
    call_out(function void()
    {
        mapping replacement_report;
        mapping replacement_row;

        replacement->replacement_burn(50);
        replacement_report = lpc_profiler("stop");
        replacement_row = find_function(replacement_report,
                                        "replacement_burn", "lfun");
        destruct(replacement);
        require(replacement_row
             && replacement_row["program"] == "replacement_base.c"
             && replacement_row["total_samples"] > 0
             && has_stack_without(replacement_report, "replacement_burn",
                                  "before_replace"),
                "replace_program retains defining program attribution");
        start_update_test();
    }, __ALARM_TIME__ + 1);
}

void start_reload_test()
{
    object first;

    write_file("profile_reload_runtime.c",
               "int profile(int n){int v=1;int s=rusage()[0];while(rusage()[0]-s<n)for(int i=0;i<10000;i++)v=(v*33+i)&0x7fffffff;return v;}\n");
    first = load_object("profile_reload_runtime");
    lpc_profiler("start", (["interval": 100]));
    first->profile(50);
    destruct(first);
    call_out(#'reload_second_generation, __ALARM_TIME__ + 1);
}

void run_test()
{
    mixed error;

    call_out(#'shutdown, 30 * __ALARM_TIME__, 1);
    error = catch(
        check_lifecycle(),
        check_function_mode(),
        check_function_edges(),
        check_sampling(),
        check_caps(),
        start_long_timer_test(); publish);
    if (error)
    {
        msg("LPC_PROFILER failure: %O\n", error);
        rm("profile_reload_runtime.c");
        rm("profile_update_runtime.c");
        rm("profile_function_reload.c");
        rm("profile_function_update.c");
        shutdown(1);
    }
}

string *epilog(int eflag)
{
    run_test();
    return 0;
}
