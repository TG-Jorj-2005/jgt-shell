# niri IPC facts observed on niri 26.04 (for P5)

Observed by Claude on 2026-12-05 through `$NIRI_SOCKET` (raw socket reads plus `niri msg --json`). Window titles were
not recorded. This is our own description of the public wire format. Do not use or copy the GPL `niri-ipc` crate.

- The transport is a Unix stream socket at `$NIRI_SOCKET`. Each request is one JSON value followed by `\n`. Each reply is
  one JSON line, `{"Ok":<response>}` or `{"Err":"<message>"}`. A malformed request gets `{"Err":"error parsing request"}`.
- `"Version"\n` gets `{"Ok":{"Version":"26.04"}}`.
- `"EventStream"\n` gets `{"Ok":"Handled"}`, then one event per line on the same connection, indefinitely. Each event is an
  object with exactly one key. The initial burst, in this order, is `WorkspacesChanged`, `WindowsChanged`,
  `KeyboardLayoutsChanged`, `OverviewOpenedOrClosed` (`is_open`), `ConfigLoaded` (`failed`) and `CastsChanged` (`casts`).
  It contains no outputs.
- Shapes:
  - `{"WorkspacesChanged":{"workspaces":[{"id":1,"idx":1,"name":"web"|null,"output":"eDP-1"|null,"is_urgent":false,"is_active":false,"is_focused":false,"active_window_id":2|null}]}}`
  - `{"WindowsChanged":{"windows":[{"id":3,"title":"…"|null,"app_id":"org.mozilla.firefox"|null,"pid":4708|null,"workspace_id":1|null,"is_focused":false,"is_floating":false,"is_urgent":false,"layout":{…},"focus_timestamp":{"secs":61,"nanos":470933084}|null}]}}`
  - `{"KeyboardLayoutsChanged":{"keyboard_layouts":{"names":["English (US)","Romanian"],"current_idx":0}}}`
  - Incremental events (shapes per the public niri IPC documentation):
    - `WorkspaceActivated{id,focused}`, `WorkspaceActiveWindowChanged{workspace_id,active_window_id|null}` and `WorkspaceUrgencyChanged{id,urgent}`.
    - `WindowOpenedOrChanged{window:{…same as above}}`, `WindowClosed{id}`, `WindowFocusChanged{id|null}`, `WindowUrgencyChanged{id,urgent}`, `WindowLayoutsChanged{changes:[…]}` and `WindowFocusTimestampChanged{…}`.
    - `KeyboardLayoutSwitched{idx}`.
  - Overview and cast schemas (source: niri-ipc 26.4.0 docs). **VERIFIED** on niri 26.04 by `tests/integration/niri_real/contract_checks.py`: the initial burst carries `OverviewOpenedOrClosed` with a boolean `is_open` and `CastsChanged` with an array, and `ToggleOverview` produces the open and closed events. A non-empty cast object is not produced in the fixture (no screencast client), so its field shape below is from the docs only (**UNVERIFIED** on the wire). [Protocol reference](https://docs.rs/niri-ipc/26.4.0/niri_ipc/)
    - `{"OverviewOpenedOrClosed":{"is_open":true}}`
    - `{"CastsChanged":{"casts":[CAST]}}`, `{"CastStartedOrChanged":{"cast":CAST}}` and `{"CastStopped":{"stream_id":N}}`.
    - `CAST` has u64 `stream_id` and `session_id`, `kind` (`"PipeWire"` or `"WlrScreencopy"`), `target` (`{"Nothing":{}}`, `{"Output":{"name":"DP-1"}}` or `{"Window":{"id":N}}`), and boolean `is_dynamic_target` and `is_active`. The adapter ignores `pid` and `pw_node_id`.
  - `WorkspaceActivated`: the workspace becomes active on its output, and other workspaces on that output become inactive. If `focused` is set, it becomes the only focused workspace.
  - `WindowOpenedOrChanged` with `is_focused:true` unfocuses all other windows.
- `"Outputs"\n` gets `{"Ok":{"Outputs":{"<name>":{"name","make","model","serial"(hardware id: never store or log),"physical_size","modes":[{"width","height","refresh_rate"(mHz),"is_preferred"}],"current_mode":idx|null,"vrr_supported","vrr_enabled","logical":{"x","y","width","height","scale","transform"}|null}}}}`.
- Actions, each followed by `\n`; the reply is `{"Ok":"Handled"}` or `{"Err":"…"}`:
  - `{"Action":{"FocusWorkspace":{"reference":{"Id":N}}}}`
  - `{"Action":{"FocusWindow":{"id":N}}}`
  - `{"Action":{"CloseWindow":{"id":N}}}`
  - `{"Action":{"MoveWindowToWorkspace":{"window_id":N,"reference":{"Id":M},"focus":false}}}`
  - Additional actions (source: niri-ipc 26.4.0 docs). **VERIFIED** on niri 26.04 by `tests/integration/niri_real/contract_checks.py`: each form below is answered `{"Ok":"Handled"}`, and the workspace forms emit `WorkspaceActivated`. Negative controls (an unknown layout value, an unknown variant, a missing field) are answered `Err`; unknown extra fields inside a known variant are ignored by niri. [Protocol reference](https://docs.rs/niri-ipc/26.4.0/niri_ipc/)
    - `{"Action":{"ToggleOverview":{}}}`
    - `{"Action":{"SwitchLayout":{"layout":"Next"}}}`, `{"Action":{"SwitchLayout":{"layout":"Prev"}}}` or `{"Action":{"SwitchLayout":{"layout":{"Index":N}}}}`, with a u8 index.
    - `{"Action":{"FocusWorkspaceUp":{}}}` or `{"Action":{"FocusWorkspaceDown":{}}}`
    - `{"Action":{"FocusMonitor":{"output":"DP-1"}}}`
- Positive integers parse as unsigned in nlohmann/json. Unknown fields and unknown events must be tolerated, because they are additive.
