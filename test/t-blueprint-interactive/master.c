#pragma strong_types, save_types

#include "/inc/base.inc"
#include "/inc/blueprint.inc"
#include "/inc/client.inc"

#include "/sys/configuration.h"
#include "/sys/interactive_info.h"

#ifdef __BLUEPRINT_UPDATE__
int checks, phase, request, second_connect_started;
int saw_string, saw_named, saw_prompt, saw_modify, saw_action;
int saw_editor, saw_snoop, saw_heartbeat, saw_callout, saw_catch, saw_shadow_catch;
object source, player, player_shadow, client, snooper, snoop_client;

void require(int condition, string description)
{
    checks++;
    if (!condition)
        raise_error("Blueprint interactive: " + description + "\n");
}

string player_source(int version)
{
    string variables = version == 1 ? "int kept=41; string removed=\"old\";\n"
        : version == 2 ? "int added=7; string removed=\"old\"; int kept=41;\n"
        : version == 3 ? "int kept=41; int added=7; int third=9;\n"
        : "int third=9; int kept=41; int added=7;\n";
    string catch_tell = version == 5
        ? "void catch_tell(string text){load_object(\"master\").caught(text," + version + ");}\n"
        : "";

    return "#pragma strong_types, save_types, init_variables\n#include \"/sys/configuration.h\"\n"
        + variables
        + "void seed(){kept=73;} int state(){return kept;} int version(){return " + version + ";}\n"
        + "string prompt(){load_object(\"master\").prompted(" + version + ");return \"\";}\n"
        + "string modify_command(string line){load_object(\"master\").modified(line," + version + ");"
          "return line==\"alias\"?\"ping\":line;}\n"
        + "int ping(string arg){write(\"ACTION_SURVIVED\\n\");load_object(\"master\").actioned(" + version + ");return 1;}\n"
        + "void string_input(string line){load_object(\"master\").input_received(line," + version + ",0);}\n"
        + "void named_input(string line){load_object(\"master\").input_received(line," + version + ",1);}\n"
        + "void wait_string(){set_this_player(this_object());input_to(\"string_input\");}\n"
        + "void wait_named(){set_this_player(this_object());input_to(symbol_function(\"named_input\",this_object()));}\n"
        + "void scheduled(){load_object(\"master\").scheduled(" + version + ");}\n"
        + "void heart_beat(){configure_object(this_object(),OC_HEART_BEAT,0);load_object(\"master\").heartbeat(" + version + ");}\n"
        + "void setup_session(){configure_object(this_object(),OC_COMMANDS_ENABLED,1);set_this_player(this_object());"
          "add_action(\"ping\",\"ping\");configure_interactive(this_object(),IC_PROMPT,symbol_function(\"prompt\",this_object()));"
          "configure_interactive(this_object(),IC_MODIFY_COMMAND,this_object());configure_object(this_object(),OC_HEART_BEAT,1);"
          "call_out(\"scheduled\",4*__ALARM_TIME__);}\n"
        + "closure inline_prompt(){return function string(){return \"\";};}\n"
        + "void hold_inline_prompt(){configure_interactive(this_object(),IC_PROMPT,inline_prompt());}\n"
        + "void restore_prompt(){configure_interactive(this_object(),IC_PROMPT,symbol_function(\"prompt\",this_object()));}\n"
        + "void start_editor(){set_this_player(this_object());ed(\"/interactive-ed\",\"editor_done\");}\n"
        + "void editor_done(){load_object(\"master\").editor_done(" + version + ");}\n"
        + catch_tell;
}

string shadow_source(int version)
{
    return "#pragma strong_types, save_types\n"
        + "int start(object ob){return shadow(ob);}\n"
        + (version == 2
           ? "int candidate_only(){return 1;}\n"
             "void catch_tell(string text){load_object(\"master\").caught(text,102);}\n"
           : "");
}

void write_player(int version)
{
    rm("interactive_player.c");
    write_file("interactive_player.c", player_source(version));
}

void finish(int failed)
{
    rm("interactive_player.c");
    rm("interactive_shadow.c");
    rm("interactive-ed");
    shutdown(failed);
}

void send_line(string line)
{
    tell_object(this_object(), line + "\n");
}

void watch_snoop()
{
    input_to("snoop_line");
}

void snoop_line(string line)
{
    load_object("master").snoop_received(line);
    input_to("snoop_line");
}

void snoop_received(string line)
{
    if (strstr(line || "", "ACTION_SURVIVED") >= 0)
        saw_snoop = 1;
}

void connect_snooper()
{
    if (client && interactive(player) && !second_connect_started)
    {
        second_connect_started = 1;
        connect_self("run_snooper", "run_snoop_client");
    }
}

void run_client() { load_object("master").connected_client(this_object()); }
void run_server() { load_object("master").connected_server(this_object()); }
void run_snooper() { load_object("master").connected_snooper(this_object()); }
void run_snoop_client() { load_object("master").connected_snoop_client(this_object()); }

void connected_client(object ob)
{
    client = ob;
    connect_snooper();
}

void connected_server(object ob)
{
    require(exec(player, ob), "exec real connection onto update target");
    destruct(ob);
    connect_snooper();
}

void connected_snoop_client(object ob)
{
    snoop_client = ob;
    snoop_client.watch_snoop();
}

void begin();
void connected_snooper(object ob)
{
    snooper = ob;
    if (snoop_client)
        begin();
    else
        call_out(#'begin, 0);
}

void inspect();
void submit(int version)
{
    write_player(version);
    request = update_blueprint("interactive_player", ({player}));
    call_out(#'inspect, __ALARM_TIME__ + 1);
}

void begin()
{
    if (!client || !snooper || !snoop_client)
    {
        call_out(#'begin, 0);
        return;
    }
    require(interactive(player) && interactive(client) && interactive(snooper)
            && interactive(snoop_client), "all real connections established");
    require(snoop(snooper, player), "snoop established before update");
    player.seed();
    player.setup_session();
    player.wait_string();
    submit(2);
}

void input_received(string line, int version, int named)
{
    require(version == (named ? 3 : 2), "pending input invokes new implementation");
    require(line == (named ? "named input" : "string input"), "pending input text preserved");
    if (named)
    {
        saw_named = 1;
        phase = 2;
        player.start_editor();
        require(interactive_info(player, II_EDITING), "ed session active before update");
        submit(4);
    }
    else
    {
        saw_string = 1;
        phase = 1;
        player.wait_named();
        submit(3);
    }
}

void prompted(int version)
{
    require(version >= 2 && version <= 6, "named closure prompt uses installed implementation");
    saw_prompt = 1;
}

void modified(string line, int version)
{
    require(line == "alias" && version == 4, "modify_command survives update");
    saw_modify = 1;
}

void actioned(int version)
{
    require(version == 4, "interactive add_action binding survives update");
    saw_action = 1;
}

void heartbeat(int version)
{
    require(version >= 2, "heartbeat invokes an installed implementation");
    saw_heartbeat = 1;
}

void scheduled(int version)
{
    require(version >= 2, "call_out invokes an installed implementation");
    saw_callout = 1;
}

void verify_command_state()
{
    require(saw_modify, "modify_command executed after update");
    require(saw_action, "add_action executed after update");
    require(saw_prompt, "named closure prompt executed after update");
    require(saw_snoop, "snoop receives output after update");
    phase = 3;
    player.hold_inline_prompt();
    submit(5);
}

void send_alias()
{
    client.send_line("alias");
    call_out(#'verify_command_state, __ALARM_TIME__);
}

void editor_done(int version)
{
    require(version == 4, "ed exit callback uses new implementation");
    saw_editor = 1;
    call_out(#'send_alias, 0);
}

void caught(string text, int version)
{
    if (strstr(text, "SHADOW_CATCH") >= 0)
    {
        require(version == 102, "updated shadow catch_tell implementation invoked");
        saw_shadow_catch = 1;
        require(saw_catch, "interactive catch_tell path was exercised before shadow-only update");
        require(interactive(player) && interactive_info(player, II_SNOOP_NEXT) == snooper
                && interactive_info(snooper, II_SNOOP_PREV) == player,
                "connection and snoop links survive the shadow-only update");
        msg("BLUEPRINT_INTERACTIVE: %d checks passed.\n", checks);
        finish(0);
        return;
    }
    if (strstr(text, "CATCH_FINAL") < 0)
        return;
    require(version == 5, "new catch_tell implementation invoked");
    saw_catch = 1;
    require(saw_string && saw_named && saw_editor && saw_snoop && saw_heartbeat
            && saw_callout && saw_modify && saw_action && saw_prompt,
            "all interactive state paths remained live");
    require(interactive(player) && interactive_info(player, II_SNOOP_NEXT) == snooper
            && interactive_info(snooper, II_SNOOP_PREV) == player,
            "connection and snoop links survive all updates");
    phase = 5;
    submit(6);
}

void inspect()
{
    mapping report = update_blueprint_result(request);

    if (phase == 6)
    {
        require(report["status"] == "completed" && report["updated"] == 1,
                sprintf("shadow-only update completes: %O", report["errors"]));
        require(function_exists("candidate_only", player_shadow),
                "shadow itself installs the catch_tell candidate");
        tell_object(player, "SHADOW_CATCH\n");
        return;
    }

    if (phase == 3)
    {
        require(report["status"] == "failed" && blueprint_outcome(report) == "LIVE_CLOSURE",
                "inline closure held by interactive refuses update");
        require(player.version() == 4 && player.state() == 73 && !report["updated"],
                "inline closure refusal leaves interactive unchanged");
        tell_object(player, "BEFORE_CATCH\n");
        player.restore_prompt();
        phase = 4;
        submit(5);
        return;
    }

    require(report["status"] == "completed", sprintf("interactive update completes: %O", report["errors"]));
    require(interactive(player) && player.state() == 73
            && player.version() == (phase >= 4 ? phase + 1 : phase + 2),
            "connection and retained variable survive update");
    require(interactive_info(player, II_SNOOP_NEXT) == snooper
            && interactive_info(snooper, II_SNOOP_PREV) == player,
            "snoop pointers survive update");
    if (phase == 0)
        client.send_line("string input");
    else if (phase == 1)
        client.send_line("named input");
    else if (phase == 2)
        client.send_line("q");
    else if (phase == 5)
    {
        require(player.version() == 6, "interactive candidate without catch_tell installed");
        tell_object(player, "CLEAR_CATCH\n");
        rm("interactive_shadow.c");
        write_file("interactive_shadow.c", shadow_source(2));
        phase = 6;
        request = update_blueprint("interactive_shadow", ({player_shadow}));
        call_out(#'inspect, __ALARM_TIME__ + 1);
    }
    else
    {
        require(phase == 4 && player.version() == 5, "final candidate installed");
        tell_object(player, "CATCH_FINAL\n");
    }
}

void run_test()
{
    call_out(#'finish, 120 * __ALARM_TIME__, 1);
    set_driver_hook(H_MODIFY_COMMAND_FNAME, "modify_command");
    write_player(1);
    write_file("interactive_shadow.c", shadow_source(1));
    source = load_object("interactive_player");
    player = clone_object(source);
    player_shadow = clone_object("interactive_shadow");
    require(player_shadow.start(player), "interactive target retains a shadow chain");
    connect_self("run_server", "run_client");
}
#else
void run_test() { shutdown(0); }
#endif

int query_allow_shadow(object ob) { return 1; }
int valid_snoop(object me, object you) { return 1; }
string *epilog(int eflag) { if (catch(run_test(); publish)) shutdown(1); return 0; }
