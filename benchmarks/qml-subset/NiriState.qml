import QtQuick
import Quickshell
import Quickshell.Io

Item {
    id: state
    readonly property string socketPath: Quickshell.env("NIRI_SOCKET") || ""
    property var workspaces: []
    property var windows: []
    property bool available: false
    property int focusOrder: 0
    readonly property string focusedApp: windows.find(window => window.focused)?.appId ?? ""
    readonly property var apps: {
        const byId = new Map();
        for (const window of windows) {
            if (!window.appId)
                continue;
            const prior = byId.get(window.appId);
            if (!prior || window.order > prior.order || (window.order === prior.order && window.id < prior.id))
                byId.set(window.appId, window);
        }
        return Array.from(byId.keys()).sort().map(id => byId.get(id));
    }

    function validId(id: var): bool {
        return Number.isSafeInteger(id) && id > 0;
    }

    function workspacePills(output: string): var {
        return workspaces.filter(workspace => workspace.output === output).sort((a, b) => a.index - b.index);
    }

    function workspaceInfo(workspace: var): var {
        return {id: workspace.id, index: workspace.idx, output: workspace.output,
                active: workspace.is_active === true, focused: workspace.is_focused === true};
    }

    function windowInfo(window: var, prior: var): var {
        const appId = typeof window.app_id === "string" && window.app_id.length <= 512 ? window.app_id : "";
        const focused = window.is_focused === true;
        return {id: window.id, appId: appId, focused: focused,
                order: focused ? ++focusOrder : (prior?.order ?? 0)};
    }

    function withFocus(window: var, focused: bool): var {
        return {id: window.id, appId: window.appId, focused: focused,
                order: focused ? ++focusOrder : window.order};
    }

    function applyEvent(line: string): void {
        if (line.length > 262144)
            return;
        try {
            const event = JSON.parse(line);
            if (Array.isArray(event.WorkspacesChanged?.workspaces)) {
                workspaces = event.WorkspacesChanged.workspaces
                    .filter(workspace => validId(workspace?.id) && validId(workspace?.idx)).map(workspaceInfo);
            } else if (Array.isArray(event.WindowsChanged?.windows)) {
                const previous = new Map(windows.map(window => [window.id, window]));
                windows = event.WindowsChanged.windows.filter(window => validId(window?.id))
                    .map(window => windowInfo(window, previous.get(window.id)));
                available = true;
            } else if (event.WorkspaceActivated) {
                const activation = event.WorkspaceActivated;
                const workspace = workspaces.find(entry => entry.id === activation.id);
                if (workspace) {
                    workspaces = workspaces.map(entry => ({
                        id: entry.id, index: entry.index, output: entry.output,
                        active: entry.output === workspace.output ? entry.id === activation.id : entry.active,
                        focused: activation.focused ? entry.id === activation.id : entry.focused
                    }));
                }
            } else if (validId(event.WindowOpenedOrChanged?.window?.id)) {
                const window = event.WindowOpenedOrChanged.window;
                const updated = windowInfo(window, windows.find(entry => entry.id === window.id));
                const others = windows.filter(entry => entry.id !== updated.id);
                windows = updated.focused ? others.map(entry => withFocus(entry, false)).concat(updated)
                                          : others.concat(updated);
            } else if (event.WindowClosed) {
                windows = windows.filter(window => window.id !== event.WindowClosed.id);
            } else if (event.WindowFocusChanged) {
                const id = event.WindowFocusChanged.id;
                windows = windows.map(window => withFocus(window, window.id === id));
            }
        } catch (_) {
            // The input can contain unknown or malformed events. Never log the payload.
        }
    }

    function sendAction(action: var): void {
        if (!socketPath || actionTimeout.running)
            return;
        request.payload = JSON.stringify({Action: action}) + "\n";
        actionTimeout.start();
        request.connected = true;
    }

    function finishAction(): void {
        request.connected = false;
        actionTimeout.stop();
    }

    Socket {
        id: events
        path: state.socketPath
        onConnectionStateChanged: {
            if (connected) {
                write('"EventStream"\n');
                flush();
            } else {
                state.workspaces = [];
                state.windows = [];
                state.available = false;
                retry.restart();
            }
        }
        onError: retry.restart()
        parser: SplitParser {
            splitMarker: "\n"
            onRead: line => state.applyEvent(line)
        }
    }

    Component.onCompleted: {
        if (socketPath)
            events.connected = true;
    }

    Timer {
        id: retry
        interval: 1000
        onTriggered: {
            if (state.socketPath && !events.connected)
                events.connected = true;
        }
    }

    Socket {
        id: request
        property string payload
        path: state.socketPath
        onConnectionStateChanged: {
            if (connected) {
                write(payload);
                flush();
            }
        }
        onError: state.finishAction()
        parser: SplitParser {
            splitMarker: "\n"
            onRead: state.finishAction()
        }
    }

    Timer {
        id: actionTimeout
        interval: 1000
        onTriggered: state.finishAction()
    }
}
