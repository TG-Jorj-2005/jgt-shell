"""Run a command inside the private niri-real fixture, or its Tier 1 counterpart."""

import argparse
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "benchmarks"))

from bench import MESA_VENDOR, FakeNiri, Session, compositor_settings, interrupt, redact_home


APP_IDS = ("phase3-a", "phase3-b-long-focused-app-id")
FOOT = ["foot", "-c", "/dev/null", "--hold"]


class ParityNiri(FakeNiri):
    def windows(self):
        windows = super().windows()
        windows.append(dict(windows[0], id=3, is_focused=False))
        return windows

    def reply(self, request):
        if request == "FocusedWindow":
            focused = next((window for window in self.windows() if window["is_focused"]), None)
            return {"Ok": {"FocusedWindow": focused}}, None
        return super().reply(request)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fake-niri", action="store_true", help="use private Sway/llvmpipe with fake niri")
    parser.add_argument("--compositor-egl-vendor", choices=("system", "mesa"))
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.command[:1] == ["--"]:
        args.command.pop(0)
    if not args.command:
        parser.error("provide a command after --")
    if args.compositor_egl_vendor == "mesa" and (args.fake_niri or not Path(MESA_VENDOR).is_file()):
        parser.error("Mesa compositor pinning requires headless niri and the Mesa GLVND manifest")
    args.compositor = "headless-sway" if args.fake_niri else "headless-niri"
    args.render_node = None
    args.allow_software = args.fake_niri
    label = "fake-niri" if args.fake_niri else "niri-real"
    if not shutil.which("niri"):
        parser.error("the checks require the installed niri CLI")
    signal.signal(signal.SIGTERM, interrupt)
    with tempfile.TemporaryDirectory(prefix="jgt-parity-", dir="/tmp") as scratch:
        scratch = Path(scratch)
        try:
            # Version probes share the same private XDG environment as the fixture.
            session = Session(scratch, args, {}, None, False, APP_IDS)
            session.settings, session.node = compositor_settings(args, session.env)
            session.start_compositor(ParityNiri)
            session.start_fixture()
            if not args.fake_niri:
                extra = session.spawn([*FOOT, "--app-id", APP_IDS[0], "--",
                                       sys.executable, "-c", "import time; time.sleep(86400)"], "foot-extra")
                session.required.append(extra)
            env = dict(session.env, JGT_PARITY_FIXTURE=label,
                       JGT_PARITY_PARENT_WAYLAND=str(session.parent_wayland))
            print(f"Fixture: {label}", flush=True)
            command = subprocess.Popen(args.command, env=env, stdin=subprocess.DEVNULL,
                                       start_new_session=True)
            session.processes.append(command)
            return command.wait()
        except KeyboardInterrupt:
            return 130
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            print(f"{label}: {redact_home(str(error))}", file=sys.stderr)
            return 1
        finally:
            if "session" in locals():
                session.cleanup()


if __name__ == "__main__":
    raise SystemExit(main())
