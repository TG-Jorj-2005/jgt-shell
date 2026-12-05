"""Verify and describe the exact build and executable used by a benchmark."""

import hashlib
import os
from pathlib import Path
import re
import subprocess

from attribution import redact_home


VERSION = re.compile(
    r"jgt-shell \S+ revision=([0-9a-f]{40}|[0-9a-f]{64}) describe=(\S+) "
    r"dirty=(true|false) build_type=(\S+)"
)


def git(root, *args):
    return subprocess.check_output(["git", "--no-optional-locks", "-C", str(root), *args],
                                   text=True, timeout=10).strip()


def git_state(root):
    head = git(root, "rev-parse", "--verify", "HEAD")
    dirty = bool(git(root, "status", "--porcelain", "--untracked-files=normal", "--ignore-submodules=none"))
    return head, dirty


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def display_path(path, root):
    if path.is_relative_to(root):
        return path.relative_to(root).as_posix()
    return redact_home(str(path))


def executable_info(path, root, env):
    if not path.is_file() or not os.access(path, os.X_OK):
        raise ValueError(f"{path.name} is unavailable or not executable")
    sha256 = digest(path)
    version = subprocess.check_output([str(path), "--version"], env=env, text=True, timeout=5).strip()
    if digest(path) != sha256:
        raise ValueError(f"{path.name} changed while verifying its version")
    return {"path": display_path(path, root), "sha256": sha256, "version_output": version}


def verify_version(version, head, dirty, build_type):
    match = VERSION.fullmatch(version)
    if not match:
        raise ValueError("jgt-shell --version is missing build provenance")
    if match[1] != head:
        raise ValueError("jgt-shell revision does not match Git HEAD")
    if (match[3] == "true") != dirty:
        raise ValueError("jgt-shell build dirty flag does not match the current tree")
    if match[4] != build_type:
        raise ValueError("jgt-shell build type does not match CMakeCache.txt")
    return match[2]


def build_cache(binary, root):
    cache = next((parent / "CMakeCache.txt" for parent in binary.parents
                  if (parent / "CMakeCache.txt").is_file()), None)
    if cache is None:
        raise ValueError("no CMakeCache.txt above jgt-shell")
    data = cache.read_text()
    source = re.search(r"^CMAKE_HOME_DIRECTORY:INTERNAL=(.+)$", data, re.MULTILINE)
    mode = re.search(r"^CMAKE_BUILD_TYPE:STRING=(.*)$", data, re.MULTILINE)
    if not source or Path(source[1]).resolve() != root or not mode:
        raise ValueError("jgt-shell CMakeCache.txt does not identify this checkout and its build type")
    return cache, mode[1] or "Unspecified"


def verify_build(binary, root, env, allow_dirty):
    head, dirty = git_state(root)
    if dirty and not allow_dirty:
        raise ValueError("Git tree is dirty. Commit the changes or explicitly use --allow-dirty.")
    cache, build_type = build_cache(binary, root)
    info = executable_info(binary, root, env)
    description = verify_version(info["version_output"], head, dirty, build_type)
    return {"git_head": head, "git_describe": description, "git_dirty": dirty,
            "allow_dirty": allow_dirty, "cmake_build_type": build_type,
            "cmake_cache_path": display_path(cache, root), **info}


def check_unchanged(args, settings, root):
    build = settings["jgt_build"]
    if git_state(root) != (build["git_head"], build["git_dirty"]):
        raise ValueError("benchmark checkout changed during measurement")
    if build_cache(args.jgt_binary, root)[1] != build["cmake_build_type"]:
        raise ValueError("jgt-shell CMakeCache.txt changed during measurement")
    if digest(args.jgt_binary) != build["sha256"]:
        raise ValueError("jgt-shell binary changed during measurement")
    if args.target == "qml" and digest(args.target_binary) != settings["target_binary"]["sha256"]:
        raise ValueError("Quickshell binary changed during measurement")
