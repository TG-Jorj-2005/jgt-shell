"""Tier 2 wire contract for the niri adapter's overview, cast and T2 action forms.

Run only inside the private niri-real fixture:
  tests/integration/niri_real/run.sh -- python3 -I tests/integration/niri_real/contract_checks.py
It talks to the fixture's private NIRI_SOCKET with the exact request lines the adapter encodes
(backends/compositors/niri/src/protocol.cpp) and checks the replies and the resulting events.
The live session's niri is never contacted: the script refuses to run outside the fixture.
"""

import json
import os
import select
import socket
import sys
import time

LINE_LIMIT = 1024 * 1024


class Stream:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(2)
        self.sock.connect(path)
        self.sock.sendall(b'"EventStream"\n')
        self.buffer = b""
        reply = self.line(2)
        if reply != {"Ok": "Handled"}:
            raise SystemExit(f"EventStream subscription failed: {reply}")

    def line(self, timeout):
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buffer:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.sock], [], [], remaining)[0]:
                return None
            chunk = self.sock.recv(65536)
            if not chunk:
                raise SystemExit("niri closed the event stream")
            self.buffer += chunk
            if len(self.buffer) > LINE_LIMIT:
                raise SystemExit("event line exceeds the adapter's 1 MiB cap")
        line, self.buffer = self.buffer.split(b"\n", 1)
        return json.loads(line)

    def until(self, kind, timeout=3, predicate=lambda body: True):
        deadline = time.monotonic() + timeout
        while (remaining := deadline - time.monotonic()) > 0:
            event = self.line(remaining)
            if event is None:
                break
            if kind in event and predicate(event[kind]):
                return event[kind]
        raise SystemExit(f"no {kind} event within {timeout} s")


def request(path, line):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as peer:
        peer.settimeout(1)
        peer.connect(path)
        peer.sendall(line.encode() + b"\n")
        data = b""
        while not data.endswith(b"\n"):
            chunk = peer.recv(65536)
            if not chunk:
                break
            data += chunk
        return json.loads(data)


def check(results, name, ok, detail=""):
    results.append((name, ok))
    print(f"{'PASS' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}", flush=True)


def valid_cast(cast):
    target = cast.get("target")
    return (isinstance(cast.get("stream_id"), int) and isinstance(cast.get("session_id"), int)
            and cast.get("kind") in {"PipeWire", "WlrScreencopy"} and isinstance(cast.get("is_active"), bool)
            and isinstance(cast.get("is_dynamic_target"), bool) and isinstance(target, dict) and len(target) == 1
            and next(iter(target)) in {"Nothing", "Output", "Window"})


def main():
    runtime = os.environ.get("XDG_RUNTIME_DIR", "")
    path = os.environ.get("NIRI_SOCKET", "")
    if not runtime.startswith("/tmp/jgt-parity-") or not path.startswith(runtime):
        raise SystemExit("refusing to run outside the private niri-real fixture")
    results = []
    stream = Stream(path)
    burst = {}
    while (event := stream.line(1.0)) is not None:
        burst.update(event)
    check(results, "initial burst carries OverviewOpenedOrClosed with a boolean is_open",
          isinstance(burst.get("OverviewOpenedOrClosed", {}).get("is_open"), bool))
    casts = burst.get("CastsChanged", {}).get("casts")
    check(results, "initial burst carries CastsChanged with a casts array",
          isinstance(casts, list) and all(valid_cast(cast) for cast in casts), f"{len(casts or [])} casts")

    version = request(path, '"Version"')
    check(results, "Version handshake", isinstance(version.get("Ok", {}).get("Version"), str),
          version.get("Ok", {}).get("Version", ""))
    outputs = request(path, '"Outputs"').get("Ok", {}).get("Outputs", {})
    output = next(iter(outputs), None)

    handled = {"Ok": "Handled"}
    reply = request(path, '{"Action":{"ToggleOverview":{}}}')
    check(results, "ToggleOverview is handled", reply == handled, json.dumps(reply))
    opened = stream.until("OverviewOpenedOrClosed", predicate=lambda body: body.get("is_open") is True)
    check(results, "ToggleOverview opens the overview", opened.get("is_open") is True)
    reply = request(path, '{"Action":{"ToggleOverview":{}}}')
    closed = stream.until("OverviewOpenedOrClosed", predicate=lambda body: body.get("is_open") is False)
    check(results, "second ToggleOverview closes it", reply == handled and closed.get("is_open") is False)

    for line in ('{"Action":{"SwitchLayout":{"layout":"Next"}}}', '{"Action":{"SwitchLayout":{"layout":"Prev"}}}',
                 '{"Action":{"SwitchLayout":{"layout":{"Index":0}}}}'):
        reply = request(path, line)
        check(results, f"{line} is handled", reply == handled, json.dumps(reply))

    for line, expected in (('{"Action":{"FocusWorkspaceDown":{}}}', "down"), ('{"Action":{"FocusWorkspaceUp":{}}}', "up")):
        reply = request(path, line)
        activated = stream.until("WorkspaceActivated", predicate=lambda body: body.get("focused") is True)
        check(results, f"FocusWorkspace{expected.title()} is handled and activates a workspace",
              reply == handled and isinstance(activated.get("id"), int), json.dumps(reply))

    if output is None:
        check(results, "Outputs lists the fixture output", False)
    else:
        reply = request(path, json.dumps({"Action": {"FocusMonitor": {"output": output}}}, separators=(",", ":")))
        check(results, "FocusMonitor with the fixture output is handled", reply == handled, json.dumps(reply))

    # Negative controls: malformed forms must not be reported as handled. (niri ignores unknown
    # fields inside a known variant, so the controls use unknown values, variants and missing fields.)
    for line in ('{"Action":{"SwitchLayout":{"layout":"Sideways"}}}', '{"Action":{"FocusWorkspaceUpward":{}}}',
                 '{"Action":{"FocusMonitor":{}}}'):
        reply = request(path, line)
        check(results, f"{line} is rejected", "Err" in reply, json.dumps(reply)[:120])

    failed = [name for name, ok in results if not ok]
    print(f"{len(results) - len(failed)}/{len(results)} contract checks passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
