"""Deterministic single-output niri fixture on a private Unix socket."""

import json
import os
import socket
import struct
import threading


def json_line(value):
    return json.dumps(value, separators=(",", ":"), allow_nan=False).encode() + b"\n"


class FakeNiri:
    """Single-output fixture. Only the private runtime directory can reach its socket."""

    layouts = ("English (US)", "Romanian")

    def __init__(self, output, width, height, app_ids):
        self.output = output
        self.width = width
        self.height = height
        self.app_ids = tuple(app_ids)
        self.indices = range(1, len(self.app_ids) + 1)
        self.active = 1
        self.layout = 0
        self.overview_open = False
        self.casts = {}
        self.stream = None
        self.lock = threading.Lock()
        self.actions = []
        self.stopped = threading.Event()
        self.listener = None
        self.thread = None
        self.path = None

    def start(self, path):
        self.listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.listener.bind(str(path))
        self.path = path
        self.listener.listen(8)
        self.listener.settimeout(0.1)
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        while not self.stopped.is_set():
            try:
                conn, _ = self.listener.accept()
            except TimeoutError:
                continue
            self.handle(conn)

    def close(self):
        self.stopped.set()
        if self.thread is not None:
            self.thread.join()
            self.thread = None
        if self.listener is not None:
            self.listener.close()
            self.listener = None
        if self.stream is not None:
            self.stream.close()
            self.stream = None
        if self.path is not None:
            self.path.unlink(missing_ok=True)
            self.path = None

    def workspaces(self):
        return [
            {"id": index, "idx": index, "name": None, "output": self.output,
             "is_urgent": False, "is_active": index == self.active,
             "is_focused": index == self.active, "active_window_id": index}
            for index in self.indices
        ]

    def windows(self):
        return [
            {"id": index, "app_id": app, "workspace_id": index,
             "is_focused": index == self.active, "is_floating": False, "is_urgent": False,
             "title": None, "pid": None, "focus_timestamp": None,
             "layout": {"pos_in_scrolling_layout": [1, 1], "tile_size": [800.0, 600.0],
                        "window_size": [800, 600], "tile_pos_in_workspace_view": [0.0, 0.0],
                        "window_offset_in_tile": [0.0, 0.0]}}
            for index, app in enumerate(self.app_ids, 1)
        ]

    def initial_events(self):
        return [
            {"WorkspacesChanged": {"workspaces": self.workspaces()}},
            {"WindowsChanged": {"windows": self.windows()}},
            {"KeyboardLayoutsChanged": {"keyboard_layouts": {"names": self.layouts,
                                                             "current_idx": self.layout}}},
            {"OverviewOpenedOrClosed": {"is_open": self.overview_open}},
            {"ConfigLoaded": {"failed": False}},
            {"CastsChanged": {"casts": list(self.casts.values())}},
        ]

    def switch(self, index):
        with self.lock:
            return self.activate(index)

    def received_actions(self):
        with self.lock:
            return self.actions.copy()

    def set_cast(self, cast):
        with self.lock:
            self.casts[cast["stream_id"]] = cast
            return self.emit({"CastStartedOrChanged": {"cast": cast}})

    def stop_cast(self, stream_id):
        with self.lock:
            self.casts.pop(stream_id, None)
            return self.emit({"CastStopped": {"stream_id": stream_id}})

    def activate(self, index):
        self.active = index
        return self.emit({"WorkspaceActivated": {"id": index, "focused": True}},
                         {"WindowFocusChanged": {"id": index}})

    def set_layout(self, index):
        self.layout = index
        return self.emit({"KeyboardLayoutSwitched": {"idx": index}})

    def toggle_overview(self):
        self.overview_open = not self.overview_open
        return self.emit({"OverviewOpenedOrClosed": {"is_open": self.overview_open}})

    def emit(self, *events):
        if self.stream is None:
            return False
        try:
            self.stream.sendall(b"".join(map(json_line, events)))
        except OSError:
            self.stream.close()
            self.stream = None
            return False
        return True

    def handle(self, conn):
        keep = False
        try:
            _, uid, _ = struct.unpack("3i", conn.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            if uid != os.getuid():
                return
            conn.settimeout(0.1)
            with conn.makefile("rb") as source:
                line = source.readline(4097)
            try:
                request = json.loads(line) if len(line) <= 4096 and line.endswith(b"\n") else None
            except (ValueError, RecursionError):
                request = None
            with self.lock:
                if request == "EventStream":
                    conn.sendall(b"".join(map(json_line, [{"Ok": "Handled"}, *self.initial_events()])))
                    if self.stream is not None:
                        self.stream.close()
                    self.stream = conn
                    keep = True
                else:
                    if isinstance(request, dict) and "Action" in request:
                        self.actions.append(request)
                    reply, update = self.reply(request)
                    conn.sendall(json_line(reply))
                    if update is not None:
                        update()
        except OSError:
            # A request or stream can be abandoned by its client.
            pass
        finally:
            if not keep:
                conn.close()

    def reply(self, request):
        if request == "Version":
            return {"Ok": {"Version": "26.04"}}, None
        if request == "Outputs":
            output = {"name": self.output, "make": "JGT", "model": "Benchmark fixture", "serial": None,
                      "physical_size": None, "current_mode": 0, "is_custom_mode": False, "vrr_supported": False,
                      "vrr_enabled": False, "modes": [{"width": self.width, "height": self.height,
                                                       "refresh_rate": 60000, "is_preferred": True}],
                      "logical": {"x": 0, "y": 0, "width": self.width, "height": self.height,
                                  "scale": 1.0, "transform": "Normal"}}
            return {"Ok": {"Outputs": {self.output: output}}}, None
        if request == "Workspaces":
            return {"Ok": {"Workspaces": self.workspaces()}}, None
        if request == "Windows":
            return {"Ok": {"Windows": self.windows()}}, None
        try:
            action, = request["Action"]
            payload = request["Action"][action]
            if action == "FocusWorkspace":
                index = payload["reference"]["Id"]
            elif action == "FocusWindow":
                index = payload["id"]
            elif action == "ToggleOverview" and payload == {}:
                return {"Ok": "Handled"}, self.toggle_overview
            elif action == "SwitchLayout":
                layout = payload["layout"]
                if layout == "Next":
                    index = (self.layout + 1) % len(self.layouts)
                elif layout == "Prev":
                    index = (self.layout - 1) % len(self.layouts)
                else:
                    index = layout["Index"]
                if type(index) is int and 0 <= index < len(self.layouts):
                    return {"Ok": "Handled"}, lambda: self.set_layout(index)
                return {"Err": "unknown layout"}, None
            elif action in ("FocusWorkspaceUp", "FocusWorkspaceDown") and payload == {}:
                index = self.active + (-1 if action == "FocusWorkspaceUp" else 1)
                if index not in self.indices:
                    return {"Ok": "Handled"}, None
            elif action == "FocusMonitor" and payload == {"output": self.output}:
                return {"Ok": "Handled"}, None
            else:
                return {"Err": "unsupported action"}, None
            if type(index) is int and index in self.indices:
                return {"Ok": "Handled"}, lambda: self.activate(index)
        except (KeyError, TypeError, ValueError):
            pass
        return {"Err": "error parsing request"}, None
