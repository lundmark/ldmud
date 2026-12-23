#pragma strong_types, save_types

#include "/inc/base.inc"
#include "/inc/blueprint.inc"

#include "/sys/object_info.h"

#ifdef __BLUEPRINT_UPDATE__
int checks, phase, request;
object *objects = ({});
string *files = ({});
object victim, sibling, shadow, upper, source;

void require(int condition, string description)
{
    checks++;
    if (!condition)
        raise_error("Blueprint shadows: " + description + "\n");
}

void remember(object ob)
{
    objects += ({ob});
}

void write_source(string name, string source)
{
    rm(name + ".c");
    write_file(name + ".c", source);
    if (member(files, name) < 0)
        files += ({name});
}

void cleanup()
{
    foreach (object ob : objects)
        if (ob) destruct(ob);
    foreach (string name : files)
        rm(name + ".c");
    objects = ({});
    files = ({});
}

string victim_source(int version, string extra)
{
    return "#pragma strong_types, save_types, init_variables\n"
        + extra
        + (version == 1 ? "int retained=41;\n" : "int added=7; int retained=41;\n")
        + "int version(){return " + version + ";}\n"
        + "int value(){return retained;}\n"
        + (version == 2 ? "int candidate_only(){return 1;}\n" : "")
        + "int marker(){return 10;}\n";
}

string shadow_source(int version, string extra)
{
    return "#pragma strong_types, save_types, init_variables\n"
        + extra
        + (version == 1 ? "int retained=51;\n" : "int added=9; int retained=51;\n")
        + "int start(object ob){return shadow(ob);}\n"
        + "int version(){return " + version + ";}\n"
        + "int value(){return retained;}\n"
        + (version == 2 ? "int candidate_only(){return 1;}\n" : "")
        + "int marker(){return " + (80 + version) + ";}\n";
}

void inspect();

void start_case()
{
    cleanup();
    if (phase == 0)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_layer", shadow_source(1, ""));
        source = load_object("shadow_victim");
        victim = clone_object(source);
        shadow = clone_object("shadow_layer");
        remember(source); remember(victim); remember(shadow);
        require(shadow.start(victim), "initial victim shadowing");
        write_source("shadow_victim", victim_source(2, ""));
        request = update_blueprint("shadow_victim", ({victim}));
    }
    else if (phase == 1)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_layer", shadow_source(1, ""));
        victim = clone_object("shadow_victim");
        source = load_object("shadow_layer");
        shadow = clone_object(source);
        remember(load_object("shadow_victim")); remember(victim); remember(source); remember(shadow);
        require(shadow.start(victim), "initial shadow program attachment");
        write_source("shadow_layer", shadow_source(2, ""));
        request = update_blueprint("shadow_layer", ({shadow}));
    }
    else if (phase == 2)
    {
        write_source("shadow_pair", shadow_source(1, ""));
        source = load_object("shadow_pair");
        victim = clone_object(source);
        shadow = clone_object(source);
        remember(source); remember(victim); remember(shadow);
        require(shadow.start(victim), "same-family shadow pair attachment");
        write_source("shadow_pair", shadow_source(2, ""));
        request = update_blueprint("shadow_pair", ({victim, shadow}));
    }
    else if (phase == 3)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_middle", shadow_source(1, "int middle(){return 1;}\n"));
        write_source("shadow_upper", shadow_source(1, "int upper(){return 1;}\n"));
        victim = clone_object("shadow_victim");
        source = load_object("shadow_middle");
        shadow = clone_object(source);
        upper = clone_object("shadow_upper");
        remember(load_object("shadow_victim")); remember(victim); remember(source); remember(shadow);
        remember(load_object("shadow_upper")); remember(upper);
        require(shadow.start(victim) && upper.start(victim), "multi-level shadow chain attachment");
        write_source("shadow_middle", shadow_source(2, "int middle(){return 2;}\n"));
        request = update_blueprint("shadow_middle", ({shadow}));
    }
    else if (phase == 4)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_layer", shadow_source(1, ""));
        source = load_object("shadow_victim");
        victim = clone_object(source);
        sibling = clone_object(source);
        shadow = clone_object("shadow_layer");
        remember(source); remember(victim); remember(sibling); remember(load_object("shadow_layer")); remember(shadow);
        require(shadow.start(victim), "no_shadow rejection setup");
        write_source("shadow_victim", victim_source(2, "#pragma no_shadow\n"));
        request = update_blueprint("shadow_victim", ({victim, sibling}));
    }
    else if (phase == 5)
    {
        write_source("shadow_parent", "int clash(){return 91;}\n");
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_layer", shadow_source(1, "inherit \"shadow_parent\";\n"));
        source = load_object("shadow_victim");
        victim = clone_object(source);
        sibling = clone_object(source);
        shadow = clone_object("shadow_layer");
        remember(load_object("shadow_parent")); remember(source); remember(victim); remember(sibling);
        remember(load_object("shadow_layer")); remember(shadow);
        require(shadow.start(victim), "inherited shadow function setup");
        write_source("shadow_victim", victim_source(2, "nomask int clash(){return 12;}\n"));
        request = update_blueprint("shadow_victim", ({victim, sibling}));
    }
    else if (phase == 6)
    {
        write_source("shadow_victim", victim_source(1, "nomask int clash(){return 12;}\n"));
        write_source("shadow_layer", shadow_source(1, ""));
        victim = clone_object("shadow_victim");
        source = load_object("shadow_layer");
        shadow = clone_object(source);
        sibling = clone_object(source);
        remember(load_object("shadow_victim")); remember(victim); remember(source); remember(shadow); remember(sibling);
        require(shadow.start(victim), "candidate shadow nomask setup");
        write_source("shadow_layer", shadow_source(2, "int clash(){return 93;}\n"));
        request = update_blueprint("shadow_layer", ({shadow, sibling}));
    }
    else if (phase == 7)
    {
        write_source("shadow_pair", shadow_source(1, ""));
        source = load_object("shadow_pair");
        victim = clone_object(source);
        shadow = clone_object(source);
        sibling = clone_object(source);
        remember(source); remember(victim); remember(shadow); remember(sibling);
        require(shadow.start(victim), "same-cohort incompatible pair setup");
        write_source("shadow_pair", shadow_source(2, "nomask int clash(){return 94;}\n"));
        request = update_blueprint("shadow_pair", ({victim, shadow, sibling}));
    }
    else if (phase == 8)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_middle", shadow_source(1, ""));
        write_source("shadow_upper", shadow_source(1, "int clash(){return 95;}\n"));
        victim = clone_object("shadow_victim");
        shadow = clone_object("shadow_middle");
        upper = clone_object("shadow_upper");
        remember(load_object("shadow_victim")); remember(victim);
        remember(load_object("shadow_middle")); remember(shadow);
        remember(load_object("shadow_upper")); remember(upper);
        require(shadow.start(victim) && upper.start(victim), "second-level nomask setup");
        write_source("shadow_victim", victim_source(2, "nomask int clash(){return 12;}\n"));
        request = update_blueprint("shadow_victim", ({victim}));
    }
    else if (phase == 9)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_middle", shadow_source(1, "#pragma no_shadow\n"));
        write_source("shadow_upper", shadow_source(1, ""));
        victim = clone_object("shadow_victim");
        shadow = clone_object("shadow_middle");
        source = load_object("shadow_upper");
        upper = clone_object(source);
        remember(load_object("shadow_victim")); remember(victim);
        remember(load_object("shadow_middle")); remember(shadow); remember(source); remember(upper);
        require(shadow.start(victim) && upper.start(victim), "middle no_shadow setup");
        write_source("shadow_upper", shadow_source(2, ""));
        request = update_blueprint("shadow_upper", ({upper}));
    }
    else if (phase == 10)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_middle", shadow_source(1, "nomask int middle_clash(){return 96;}\n"));
        write_source("shadow_upper", shadow_source(1, "int middle_clash(){return 97;}\n"));
        victim = clone_object("shadow_victim");
        shadow = clone_object("shadow_middle");
        source = load_object("shadow_upper");
        upper = clone_object(source);
        remember(load_object("shadow_victim")); remember(victim);
        remember(load_object("shadow_middle")); remember(shadow); remember(source); remember(upper);
        require(shadow.start(victim) && upper.start(victim), "middle nomask setup");
        write_source("shadow_upper", shadow_source(2, "int middle_clash(){return 98;}\n"));
        request = update_blueprint("shadow_upper", ({upper}));
    }
    else if (phase == 11)
    {
        write_source("nomask_victim_parent", "#pragma strong_types, save_types\nnomask int clash(){return 99;}\n");
        write_source("shadow_victim", victim_source(1, "private inherit \"nomask_victim_parent\";\n"));
        write_source("shadow_layer", shadow_source(1, "int clash(){return 100;}\n"));
        source = load_object("shadow_victim");
        victim = clone_object(source);
        sibling = clone_object(source);
        shadow = clone_object("shadow_layer");
        remember(load_object("nomask_victim_parent")); remember(source); remember(victim); remember(sibling);
        remember(load_object("shadow_layer")); remember(shadow);
        require(shadow.start(victim), "inherited victim nomask setup");
        write_source("shadow_victim", victim_source(2, "inherit \"nomask_victim_parent\";\n"));
        request = update_blueprint("shadow_victim", ({victim, sibling}));
    }
    else if (phase == 12)
    {
        object direct_victim, direct_shadow;
        mixed err;

        write_source("victim_parent", "#pragma strong_types, save_types\nint clash(){return 99;}\n");
        write_source("shadow_victim", victim_source(1, "inherit \"victim_parent\";\n"));
        write_source("shadow_direct_victim", victim_source(2, "nomask inherit \"victim_parent\";\n"));
        write_source("shadow_layer", shadow_source(1, "int clash(){return 100;}\n"));
        source = load_object("shadow_victim");
        victim = clone_object(source);
        sibling = clone_object(source);
        shadow = clone_object("shadow_layer");
        direct_victim = clone_object("shadow_direct_victim");
        direct_shadow = clone_object("shadow_layer");
        remember(load_object("victim_parent")); remember(source); remember(victim); remember(sibling);
        remember(load_object("shadow_direct_victim")); remember(load_object("shadow_layer"));
        remember(shadow);
        err = catch(direct_shadow.start(direct_victim); publish);
        require(stringp(err) && strstr(err, "nomask") >= 0,
                "normal shadow rejects nomask applied by an inherit modifier");
        destruct(direct_shadow);
        destruct(direct_victim);
        require(shadow.start(victim), "inherit-modifier victim nomask setup");
        write_source("shadow_victim", victim_source(2, "nomask inherit \"victim_parent\";\n"));
        request = update_blueprint("shadow_victim", ({victim, sibling}));
    }
    else if (phase == 13)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_layer", shadow_source(1, "int clash(){return 101;}\n"));
        source = load_object("shadow_victim");
        shadow = clone_object("shadow_layer");
        remember(source); remember(load_object("shadow_layer")); remember(shadow);
        require(shadow.start(source), "shadowed path-source blueprint setup");
        write_source("shadow_victim", victim_source(2, "nomask int clash(){return 12;}\n"));
        request = update_blueprint("shadow_victim", ({}));
    }
    else if (phase == 14)
    {
        write_source("shadow_victim", victim_source(1, ""));
        write_source("shadow_layer", shadow_source(1, ""));
        source = load_object("shadow_victim");
        victim = clone_object(source);
        shadow = clone_object("shadow_layer");
        remember(victim); remember(load_object("shadow_layer")); remember(shadow);
        require(shadow.start(victim), "shadowed object-source clone setup");
        destruct(source);
        write_source("shadow_victim", victim_source(2, ""));
        source = load_object("shadow_victim");
        remember(source);
        request = update_blueprint(source, ({victim}));
    }
    else
    {
        msg("BLUEPRINT_SHADOW: %d checks passed.\n", checks);
        cleanup();
        shutdown(0);
        return;
    }
    call_out(#'inspect, __ALARM_TIME__ + 1);
}

void inspect()
{
    mapping report = update_blueprint_result(request);
    object *live = filter(objects, (: objectp($1) && clonep($1) :));
    int expected = phase == 2 ? 2 : 1;

    if (phase < 4 || phase == 9 || phase == 10 || phase == 14)
    {
        require(report["status"] == "completed", sprintf("supported shadow update completes: %O", report["errors"]));
        require(report["updated"] == expected
                && report["blueprint_updated"] == (phase != 14),
                "supported shadow update installs the exact selected cohort");
        require(sizeof(filter(live, (: object_info($1, OI_SHADOW_PREV) || object_info($1, OI_SHADOW_NEXT) :))) >= 2,
                "shadow links survive installation");
        if (phase == 0)
        {
            require(function_exists("candidate_only", victim)
                    && funcall(symbol_function("version", victim)) == 2
                    && funcall(symbol_function("value", victim)) == 41,
                    "victim alone installs its candidate and retains its value");
            require(victim.marker() == 81, "calls through the victim still reach the existing shadow");
        }
        else if (phase == 1)
        {
            require(function_exists("candidate_only", shadow)
                    && funcall(symbol_function("version", shadow)) == 2
                    && funcall(symbol_function("value", shadow)) == 51,
                    "shadow alone installs its candidate and retains its value");
            require(victim.marker() == 82, "calls through the victim reach the updated shadow");
        }
        else if (phase == 2)
        {
            require(function_exists("candidate_only", victim)
                    && function_exists("candidate_only", shadow)
                    && funcall(symbol_function("value", victim)) == 51
                    && funcall(symbol_function("value", shadow)) == 51,
                    "both same-family chain members update and retain their values");
            require(victim.marker() == 82, "same-family calls reach the updated top shadow");
        }
        else if (phase == 3)
        {
            require(function_exists("candidate_only", shadow)
                    && funcall(symbol_function("version", shadow)) == 2
                    && funcall(symbol_function("value", shadow)) == 51,
                    "middle shadow alone installs its candidate and retains its value");
            require(victim.marker() == 81, "calls still reach the unchanged upper shadow first");
        }
        else if (phase == 9 || phase == 10)
        {
            require(function_exists("candidate_only", upper)
                    && funcall(symbol_function("version", upper)) == 2
                    && funcall(symbol_function("value", upper)) == 51,
                    "upper shadow updates despite legal middle-only restrictions");
            require(victim.marker() == 82, "calls through the chain reach the updated upper shadow");
        }
        else
        {
            require(function_exists("candidate_only", victim)
                    && funcall(symbol_function("version", victim)) == 2
                    && funcall(symbol_function("value", victim)) == 41,
                    "object-source candidate updates the shadowed clone and retains its value");
            require(victim.marker() == 81,
                    "object-source update preserves calls through the existing shadow");
        }
    }
    else
    {
        mapping *rows;
        rows = filter(report["errors"], (: $1["code"] == "SHADOW_INCOMPATIBLE" && $1["object"] :));
        require(report["status"] == "failed"
                && (phase >= 11 ? sizeof(rows) : blueprint_outcome(report) == "SHADOW_INCOMPATIBLE"),
                sprintf("shadow rule rejection is explicit: %O", report["errors"]));
        require(!report["updated"] && !report["blueprint_updated"], "shadow rejection leaves cohort unpublished");
        require(!sizeof(filter(live, (: function_exists("candidate_only", $1) :))),
                "shadow rejection leaves every selected object unchanged");
        require(sizeof(rows) == 1, "each incompatible shadow/base pair is reported exactly once");
        if (phase != 4)
            require(rows[0]["name"] == "clash", "nomask diagnostic identifies the clashing function");
        if (phase == 7)
            require(rows[0]["object"] == object_name(shadow),
                    "same-cohort diagnostic is owned by the shadow");
        if (phase == 8)
        {
            require(rows[0]["object"] == object_name(upper),
                    "cross-family diagnostic is owned by the offending shadow");
            require(rows[0]["old_generation"] == 0,
                    "cross-family shadow generation is not linked to request schema evidence");
        }
        if (phase == 13)
        {
            require(rows[0]["object"] == object_name(shadow),
                    "path-source blueprint diagnostic is owned by its shadow");
            require(rows[0]["old_generation"] == 0,
                    "unselected blueprint shadow has no request schema generation");
        }
    }
    phase++;
    start_case();
}

void run_test()
{
    call_out(#'shutdown, 120 * __ALARM_TIME__, 1);
    start_case();
}
#else
void run_test() { shutdown(0); }
#endif

int query_allow_shadow(object ob) { return 1; }
string *epilog(int eflag) { if (catch(run_test(); publish)) shutdown(1); return 0; }
