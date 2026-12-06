#include "protocol.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace jgt;
using namespace jgt::niri::protocol;
using namespace jgt::platform;

TEST_CASE("niri line buffering handles fragments and caps every line", "[unit]") {
    LineBuffer buffer(4);
    std::vector<std::string> lines;
    const auto consume = [&](std::string_view text) -> Result<void> {
        lines.emplace_back(text);
        return {};
    };
    REQUIRE(buffer.append("ab", consume));
    CHECK(lines.empty());
    REQUIRE(buffer.append("cd\nx\n12", consume));
    REQUIRE(buffer.append("34\n\n", consume));
    CHECK(lines == std::vector<std::string>{"abcd", "x", "1234", ""});

    for (const auto text : {"12345\n", "12345", "ok\n12345", "ok\n12345\n"}) {
        LineBuffer fresh(4);
        const auto result = fresh.append(text, consume);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::NIRI_002);
    }
    REQUIRE(buffer.append("12", consume));
    const auto result = buffer.append("345\n", consume);
    REQUIRE_FALSE(result);
    CHECK(result.error().code == ErrorCode::NIRI_002);
}

TEST_CASE("niri event model applies baselines and focus changes", "[unit]") {
    Model model(19);
    REQUIRE(model.apply(R"({"WorkspacesChanged":{"workspaces":[
        {"id":5,"idx":1,"name":null,"output":"B","is_active":true,"is_focused":false,"is_urgent":false,"active_window_id":null},
        {"id":3,"idx":3,"name":"work","output":"A","is_active":false,"is_focused":false,"is_urgent":false,"active_window_id":null},
        {"id":8,"idx":1,"name":null,"output":"A","is_active":true,"is_focused":true,"is_urgent":false,"active_window_id":7}]}})").value());
    auto snapshot = model.snapshot();
    CHECK(snapshot.generation == 19);
    REQUIRE(snapshot.workspaces.size() == 3);
    CHECK(snapshot.workspaces[0].id == WorkspaceId{8, 19});
    CHECK(snapshot.workspaces[1].id == WorkspaceId{3, 19});
    CHECK(snapshot.workspaces[2].id == WorkspaceId{5, 19});
    CHECK(snapshot.focusedOutput == "A");
    CHECK_FALSE(snapshot.workspacesStale);
    CHECK(snapshot.windowsStale);
    CHECK(snapshot.keyboardLayoutsStale);
    CHECK_FALSE(model.complete());

    REQUIRE(model.apply(R"({"WindowsChanged":{"windows":[
        {"id":7,"workspace_id":8,"title":"private","app_id":"app","is_focused":true,"is_urgent":false,"is_fullscreen":true,
         "pid":123,"is_floating":false,"layout":{},"focus_timestamp":null}]}})").value());
    REQUIRE(model.apply(R"({"KeyboardLayoutsChanged":{"keyboard_layouts":{"names":["US","RO"],"current_idx":0}}})").value());
    REQUIRE(model.complete());
    CHECK(model.snapshot().overviewStale);
    CHECK(model.snapshot().castsStale);
    CHECK_FALSE(model.capabilities().overview);
    CHECK_FALSE(model.capabilities().casts);
    CHECK(model.capabilities().keyboardLayoutSwitching);
    REQUIRE(model.apply(R"({"WorkspaceActivated":{"id":3,"focused":false}})").value());
    snapshot = model.snapshot();
    CHECK_FALSE(snapshot.workspaces[0].active);
    CHECK(snapshot.workspaces[0].focused);
    CHECK(snapshot.workspaces[1].active);
    CHECK(snapshot.workspaces[2].active);

    REQUIRE(model.apply(R"({"WorkspaceActivated":{"id":5,"focused":true}})").value());
    REQUIRE(model.apply(R"({"WindowOpenedOrChanged":{"window":{
        "id":9,"workspace_id":null,"title":null,"app_id":null,"is_focused":true,"is_urgent":false,
        "pid":null,"is_floating":true,"layout":{},"focus_timestamp":{"secs":1,"nanos":2}}}})").value());
    snapshot = model.snapshot();
    REQUIRE(snapshot.windows.size() == 2);
    CHECK_FALSE(snapshot.windowsStale);
    CHECK_FALSE(snapshot.keyboardLayoutsStale);
    CHECK_FALSE(snapshot.workspaces[0].focused);
    CHECK(snapshot.workspaces[2].focused);
    CHECK(snapshot.focusedOutput == "B");
    CHECK(snapshot.windows[0].id == WindowId{7, 19});
    CHECK(snapshot.windows[0].workspace == WorkspaceId{8, 19});
    CHECK_FALSE(snapshot.windows[0].focused);
    CHECK(snapshot.windows[0].fullscreen);
    CHECK(snapshot.windows[1].focused);
    CHECK_FALSE(snapshot.windows[1].fullscreen);

    REQUIRE(model.apply(R"({"WindowFocusChanged":{"id":7}})").value());
    CHECK(model.snapshot().windows[0].focused);
    REQUIRE(model.apply(R"({"WindowFocusChanged":{"id":null}})").value());
    REQUIRE(model.apply(R"({"WindowUrgencyChanged":{"id":7,"urgent":true}})").value());
    REQUIRE(model.apply(R"({"KeyboardLayoutSwitched":{"idx":1}})").value());
    for (const auto event : {
        R"({"WorkspaceUrgencyChanged":{"id":3,"urgent":true}})",
        R"({"WorkspaceActiveWindowChanged":{"workspace_id":3,"active_window_id":null}})",
        R"({"WindowFocusTimestampChanged":{"id":7,"focus_timestamp":{"secs":2,"nanos":0}}})",
        R"({"WindowLayoutsChanged":{"changes":[[7,{}]]}})",
        R"({"ConfigLoaded":{"failed":false}})",
        R"({"FutureEvent":42})"}) {
        CHECK_FALSE(model.apply(event).value());
    }
    REQUIRE(model.apply(R"({"WindowClosed":{"id":9}})").value());
    snapshot = model.snapshot();
    REQUIRE(snapshot.windows.size() == 1);
    CHECK_FALSE(snapshot.windows[0].focused);
    CHECK(snapshot.windows[0].urgent);
    CHECK(snapshot.activeKeyboardLayout == 1);
    REQUIRE(model.apply(R"({"WorkspacesChanged":{"workspaces":[]}})").value());
    CHECK_FALSE(model.snapshot().focusedOutput);
}

TEST_CASE("niri applies overview and cast events independently of the snapshot barrier", "[unit]") {
    Model model(19);
    REQUIRE(model.apply(R"({"OverviewOpenedOrClosed":{"is_open":true}})").value());
    CHECK(model.snapshot().overviewOpen);
    CHECK_FALSE(model.snapshot().overviewStale);
    CHECK(model.capabilities().supports(CompositorActionKind::ToggleOverview));
    REQUIRE(model.apply(R"({"OverviewOpenedOrClosed":{"is_open":false}})").value());
    CHECK_FALSE(model.snapshot().overviewOpen);
    CHECK_FALSE(model.snapshot().overviewStale);
    REQUIRE(model.apply(R"({"CastsChanged":{"casts":[{
        "stream_id":1,"session_id":9,"kind":"PipeWire","target":{"Output":{"name":"DP-1"}},
        "is_dynamic_target":true,"is_active":true,"pid":"ignored","pw_node_id":{}}]}})").value());
    auto snapshot = model.snapshot();
    CHECK_FALSE(snapshot.castsStale);
    CHECK(model.capabilities().casts);
    REQUIRE(snapshot.casts.size() == 1);
    CHECK(snapshot.casts[0].streamId == 1);
    CHECK(snapshot.casts[0].sessionId == 9);
    CHECK(snapshot.casts[0].kind == CastKind::PipeWire);
    CHECK(snapshot.casts[0].target == CastTarget{std::string{"DP-1"}});
    CHECK(snapshot.casts[0].dynamicTarget);
    CHECK(snapshot.casts[0].active);

    REQUIRE(model.apply(R"({"CastStartedOrChanged":{"cast":{
        "stream_id":1,"session_id":9,"kind":"WlrScreencopy","target":{"Window":{"id":7}},
        "is_dynamic_target":false,"is_active":false}}})").value());
    REQUIRE(model.apply(R"({"CastStartedOrChanged":{"cast":{
        "stream_id":2,"session_id":9,"kind":"FutureKind","target":{"Nothing":{}},
        "is_dynamic_target":false,"is_active":true}}})").value());
    snapshot = model.snapshot();
    REQUIRE(snapshot.casts.size() == 2);
    CHECK(snapshot.casts[0].kind == CastKind::WlrScreencopy);
    CHECK(snapshot.casts[0].target == CastTarget{WindowId{7, 19}});
    CHECK_FALSE(snapshot.casts[0].dynamicTarget);
    CHECK_FALSE(snapshot.casts[0].active);
    CHECK(snapshot.casts[1].kind == CastKind::Unknown);
    CHECK(snapshot.casts[1].target == CastTarget{});
    REQUIRE(model.apply(R"({"CastStopped":{"stream_id":1}})").value());
    snapshot = model.snapshot();
    REQUIRE(snapshot.casts.size() == 1);
    CHECK(snapshot.casts[0].streamId == 2);
    REQUIRE(model.apply(R"({"CastsChanged":{"casts":[]}})").value());
    CHECK(model.snapshot().casts.empty());
    CHECK_FALSE(model.snapshot().castsStale);
    CHECK_FALSE(model.complete());
}

TEST_CASE("niri isolates malformed cast events from the other model domains", "[unit]") {
    Model model(3);
    REQUIRE(model.apply(R"({"OverviewOpenedOrClosed":{"is_open":true}})").value());
    REQUIRE(model.apply(R"({"WorkspacesChanged":{"workspaces":[]}})").value());
    REQUIRE(model.apply(R"({"WindowsChanged":{"windows":[]}})").value());
    REQUIRE(model.apply(R"({"KeyboardLayoutsChanged":{"keyboard_layouts":{"names":["US"],"current_idx":0}}})").value());
    constexpr auto initial = R"({"CastsChanged":{"casts":[{
        "stream_id":1,"session_id":2,"kind":"PipeWire","target":{"Nothing":{}},
        "is_dynamic_target":false,"is_active":true}]}})";
    for (const auto event : {
        R"({"CastsChanged":{"casts":[null]}})",
        R"({"CastsChanged":{"casts":[
            {"stream_id":1,"session_id":2,"kind":"PipeWire","target":{"Nothing":{}},"is_dynamic_target":false,"is_active":true},
            {"stream_id":1,"session_id":2,"kind":"PipeWire","target":{"Nothing":{}},"is_dynamic_target":false,"is_active":true}]}})",
        R"({"CastStartedOrChanged":{"cast":{
            "stream_id":2,"session_id":2,"kind":"PipeWire","target":{"Window":{"id":-1}},
            "is_dynamic_target":false,"is_active":true}}})",
        R"({"CastStopped":{"stream_id":-1}})"}) {
        CAPTURE(event);
        REQUIRE(model.apply(initial).value());
        const auto result = model.apply(event);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::NIRI_002);
        const auto snapshot = model.snapshot();
        CHECK(snapshot.casts.empty());
        CHECK(snapshot.castsStale);
        CHECK(snapshot.overviewOpen);
        CHECK_FALSE(snapshot.overviewStale);
        CHECK(model.complete());
        CHECK_FALSE(model.capabilities().casts);
    }
}

TEST_CASE("niri event model rejects malformed or inconsistent events", "[unit]") {
    Model model(1);
    for (const auto event : {
        "{", "{}", "[]", R"({"Unknown":0,"Other":0})", R"({"Unknown":0,"Unknown":1})",
        R"({"WorkspacesChanged":{"workspaces":"bad"}})",
        R"({"WorkspacesChanged":{"workspaces":"bad","workspaces":[]}})",
        R"({"WindowsChanged":{"windows":[null]}})",
        R"({"WorkspaceActivated":{"id":1,"focused":true}})",
        R"({"WindowClosed":{"id":-1}})",
        R"({"WindowFocusChanged":{"id":1}})",
        R"({"KeyboardLayoutSwitched":{"idx":0}})",
        R"({"WindowLayoutsChanged":{"changes":[[0,[]]]}})",
        R"({"WindowFocusTimestampChanged":{"id":1,"focus_timestamp":42}})",
        R"({"OverviewOpenedOrClosed":{"is_open":0}})",
        R"({"ConfigLoaded":{"failed":null}})",
        R"({"CastsChanged":{"casts":{}}})"}) {
        CAPTURE(event);
        const auto result = model.apply(event);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::NIRI_002);
    }
    constexpr char embeddedNul[] = "{\"Unknown\":0}\0garbage";
    CHECK_FALSE(model.apply(std::string_view(embeddedNul, sizeof(embeddedNul) - 1)));
    CHECK_FALSE(model.complete());
}

TEST_CASE("niri encodes actions and checks both ID generations", "[unit]") {
    CHECK(encodeAction(FocusWorkspace{{2, 1}}).value() == R"({"Action":{"FocusWorkspace":{"reference":{"Id":2}}}})" "\n");
    CHECK(encodeAction(FocusWindow{{4, 1}}).value() == R"({"Action":{"FocusWindow":{"id":4}}})" "\n");
    CHECK(encodeAction(CloseWindow{{4, 1}}).value() == R"({"Action":{"CloseWindow":{"id":4}}})" "\n");
    CHECK(encodeAction(MoveWindowToWorkspace{{4, 1}, {2, 1}}).value() ==
          R"({"Action":{"MoveWindowToWorkspace":{"window_id":4,"reference":{"Id":2},"focus":false}}})" "\n");
    CHECK(currentGeneration(MoveWindowToWorkspace{{4, 1}, {2, 1}}, 1));
    CHECK_FALSE(currentGeneration(MoveWindowToWorkspace{{4, 1}, {2, 2}}, 1));
    CHECK_FALSE(currentGeneration(MoveWindowToWorkspace{{4, 2}, {2, 1}}, 1));
}

TEST_CASE("niri encodes the new action tags and validates focus output names", "[unit]") {
    using Layout = SwitchKeyboardLayout;
    using Direction = FocusWorkspaceRelative::Direction;
    using Case = std::pair<CompositorAction, std::string_view>;
    const Case cases[]{
        {ToggleOverview{}, R"({"Action":{"ToggleOverview":{}}})" "\n"},
        {Layout{Layout::Next{}}, R"({"Action":{"SwitchLayout":{"layout":"Next"}}})" "\n"},
        {Layout{Layout::Prev{}}, R"({"Action":{"SwitchLayout":{"layout":"Prev"}}})" "\n"},
        {Layout{Layout::Index{255}}, R"({"Action":{"SwitchLayout":{"layout":{"Index":255}}}})" "\n"},
        {FocusWorkspaceRelative{Direction::Up}, R"({"Action":{"FocusWorkspaceUp":{}}})" "\n"},
        {FocusWorkspaceRelative{Direction::Down}, R"({"Action":{"FocusWorkspaceDown":{}}})" "\n"},
        {FocusOutput{"DP-1"}, R"({"Action":{"FocusMonitor":{"output":"DP-1"}}})" "\n"},
        {FocusOutput{"DP-\""}, R"({"Action":{"FocusMonitor":{"output":"DP-\""}}})" "\n"},
    };
    for (const auto& [action, expected] : cases) {
        CAPTURE(expected);
        CHECK(encodeAction(action).value() == expected);
        CHECK(currentGeneration(action, 19));
    }
    CHECK(encodeAction(FocusOutput{std::string(64, 'x')}));
    CHECK(encodeAction(FocusOutput{"DP-ș"}));
    for (const auto& name : {std::string{}, std::string(65, 'x'), std::string("DP\0-1", 5),
                            std::string("DP\n"), std::string("DP\x7f"), std::string("DP\xc2\x85"),
                            std::string("DP\xff")}) {
        const auto result = encodeAction(FocusOutput{name});
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::NIRI_007);
        CHECK(result.error().outcome == ErrorOutcome::NotApplied);
    }
}

TEST_CASE("niri parses replies without retaining rejection text", "[unit]") {
    CHECK(parseHandled(R"({"Ok":"Handled"})"));
    auto rejection = parseHandled(R"({"Err":"private-marker"})");
    REQUIRE_FALSE(rejection);
    CHECK(rejection.error().code == ErrorCode::NIRI_004);
    CHECK(rejection.error().outcome == ErrorOutcome::NotApplied);
    CHECK(rejection.error().message.find("private-marker") == std::string_view::npos);
    CHECK_FALSE(parseHandled(R"({"Err":42})"));
    CHECK_FALSE(parseHandled(R"({"Ok":"wrong"})"));
    CHECK(parseVersion(R"({"Ok":{"Version":"26.04"}})").value() == "26.04");
    CHECK_FALSE(parseVersion(R"({"Ok":{"Version":26}})"));
    CHECK_FALSE(parseVersion(R"({"Ok":{"Version":26,"Version":"26.04"}})"));
    const auto outputs = parseOutputs(R"({"Ok":{"Outputs":{"DP-1":{
        "name":"DP-1","make":"A","model":"B","serial":"private-marker",
        "modes":[{"width":3840,"height":2160,"refresh_rate":59999,"is_preferred":true}],
        "current_mode":0,"logical":{"x":-10,"y":0,"width":1920,"height":1080,"scale":2,"transform":"Normal"}
    }}}})");
    REQUIRE(outputs);
    REQUIRE(outputs->size() == 1);
    CHECK(outputs->front().name == "DP-1");
    CHECK(outputs->front().serial == "private-marker");
    CHECK(outputs->front().logicalX == -10);
    CHECK(outputs->front().scale == 2.0);
    CHECK(outputs->front().pixelWidth == 3840);
    CHECK(outputs->front().refreshMilliHz == 59999);
    CHECK_FALSE(parseOutputs(R"({"Ok":{"Outputs":{"DP-1":{"current_mode":999}}}})"));
}

TEST_CASE("niri bounds optional output serials without exposing them in errors", "[unit]") {
    const auto output = [](std::string_view serial) {
        return parseOutputs(std::string(R"({"Ok":{"Outputs":{"DP-1":{
            "name":"DP-1","make":null,"model":null,"modes":[],"current_mode":null,"logical":null)") +
            std::string(serial) + "}}}}");
    };
    const auto absent = output("");
    REQUIRE(absent);
    CHECK_FALSE(absent->front().serial);
    const auto blank = output(R"(,"serial":null)");
    REQUIRE(blank);
    CHECK_FALSE(blank->front().serial);
    const auto limit = "private-marker" + std::string(242, 's');
    const auto accepted = output(",\"serial\":\"" + limit + '"');
    REQUIRE(accepted);
    CHECK(accepted->front().serial == limit);
    const auto rejected = output(",\"serial\":\"" + limit + "x\"");
    REQUIRE_FALSE(rejected);
    CHECK(rejected.error().code == ErrorCode::NIRI_002);
    CHECK(rejected.error().message.find("private-marker") == std::string_view::npos);
    CHECK_FALSE(output(R"(,"serial":42)"));
    CHECK_FALSE(output(R"(,"serial":"invalid\u0000serial")"));
}
