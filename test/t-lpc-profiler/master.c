#define OWN_PRIVILEGE_VIOLATION

#include "/sys/configuration.h"
#include "/inc/base.inc"
#include "/inc/gc.inc"

int checks;
int allow_profiler = 1;
int update_request;
object update_target;

void start_reload_test();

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

mapping find_function(mapping report, string function_name, string kind)
{
    foreach (mapping row: report["functions"])
        if (row["function"] == function_name && row["kind"] == kind)
            return row;
    return 0;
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
            "unsupported mode is rejected");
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
    start_gc(#'finish_after_gc);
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
        check_sampling(),
        check_caps(),
        start_long_timer_test(); publish);
    if (error)
    {
        msg("LPC_PROFILER failure: %O\n", error);
        rm("profile_reload_runtime.c");
        rm("profile_update_runtime.c");
        shutdown(1);
    }
}

string *epilog(int eflag)
{
    run_test();
    return 0;
}
