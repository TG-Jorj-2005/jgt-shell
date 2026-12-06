#!/usr/bin/env python3
"""Regenerates the seed corpus in tests/fuzz/corpus from the unit-test fixtures.

Seeds are the raw string literals and quoted inputs already reviewed in the unit tests, plus a
few hand-written edge cases. Every seed file is named by the SHA-256 prefix of its contents, so
regeneration is deterministic and crash reproducers saved by scripts/fuzz/run.sh sit beside
the seeds without colliding. Existing files are kept; the script only adds missing seeds.

Usage: python3 -I scripts/fuzz/make_seeds.py
"""

import hashlib
import json
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[2]
CORPUS = ROOT / "tests" / "fuzz" / "corpus"
RAW = re.compile(r'R"([a-z]*)\((.*?)\)\1"', re.S)


def raw_strings(relative):
    text = (ROOT / relative).read_text(encoding="utf-8")
    return [match.group(2) for match in RAW.finditer(text)]


def quoted_arguments(relative, function):
    text = (ROOT / relative).read_text(encoding="utf-8")
    pattern = re.compile(re.escape(function) + r'\("((?:[^"\\]|\\.)*)"\)')
    values = []
    for match in pattern.finditer(text):
        values.append(match.group(1).encode("utf-8").decode("unicode_escape").encode("latin-1"))
    return values


def json_line(text):
    """Collapses a pretty-printed JSON fixture onto one line; keeps invalid text unchanged."""
    try:
        return json.dumps(json.loads(text), separators=(",", ":"), ensure_ascii=False)
    except ValueError:
        return " ".join(part.strip() for part in text.splitlines())


def write(target, payload):
    directory = CORPUS / target
    directory.mkdir(parents=True, exist_ok=True)
    name = hashlib.sha256(payload).hexdigest()[:16]
    path = directory / name
    if not path.exists():
        path.write_bytes(payload)


def utf8(text):
    return text.encode("utf-8")


def main():
    niri_lines = [json_line(text) for text in raw_strings("tests/unit/niri/protocol.cpp")]
    replies = ['{"Ok":"Handled"}', '{"Ok":{"Version":"26.04"}}', '{"Err":"no such action"}',
               '{"Ok":{"Outputs":{"DP-1":{"name":"DP-1","make":"Make","model":"Model","serial":null,'
               '"physical_size":[600,340],"modes":[{"width":2560,"height":1440,"refresh_rate":144000,'
               '"is_preferred":true}],"current_mode":0,"vrr_supported":false,"vrr_enabled":false,'
               '"logical":{"x":0,"y":0,"width":2560,"height":1440,"scale":1.0,"transform":"Normal"}}}}}']
    session = "\n".join(niri_lines + replies) + "\n"
    for selector in (0, 0x17, 0x80, 0xFF):
        write("niri_protocol", bytes([selector]) + utf8(session))
    for line in niri_lines + replies:
        write("niri_protocol", b"\x05" + utf8(line) + b"\n")

    for line in niri_lines + replies:
        write("bounded_json", b"\x48" + utf8(line))
    for edge in ('{"a":1,"a":2}', "[" * 20 + "]" * 20, '"\\ud800"', '{"k":"\x00"}', "1e400", "-0.0",
                 '{"nested":{"array":[1,2,[3,[4,[5]]]]}}', '"éăț"'):
        write("bounded_json", b"\xEF" + utf8(edge))

    for text in raw_strings("tests/unit/services/audio.cpp"):
        document = utf8(json_line(text))
        for selector in (0, 7, 0x40):
            write("pipewire_dump", bytes([selector]) + document)
        write("pipewire_dump", b"\x03" + document + b"\n" + document)

    # Realistic pw-dump objects: an audio sink and source with Props, the default metadata,
    # a non-audio node and a removal. The unit-test fixtures alone never reach applyProps.
    sink = {"id": 51, "type": "PipeWire:Interface:Node", "info": {
        "props": {"media.class": "Audio/Sink", "node.name": "alsa_output.pci.analog-stereo",
                  "node.description": "Analog Stereo \u0219", "audio.channels": 2},
        "params": {"Props": [{"mute": False, "channelVolumes": [0.4, 0.5], "volume": 1.0}]}}}
    source = {"id": 52, "type": "PipeWire:Interface:Node", "info": {
        "props": {"media.class": "Audio/Source", "node.name": "alsa_input.pci.analog-stereo",
                  "audio.channels": "1"},
        "params": {"Props": [{"mute": True, "volume": 0.125}]}}}
    metadata = {"id": 40, "type": "PipeWire:Interface:Metadata", "props": {"metadata.name": "default"},
                "metadata": [{"subject": 0, "key": "default.audio.sink",
                              "value": {"name": "alsa_output.pci.analog-stereo"}},
                             {"subject": 0, "key": "default.audio.source",
                              "value": "{\"name\":\"alsa_input.pci.analog-stereo\"}"}]}
    video = {"id": 60, "type": "PipeWire:Interface:Node", "info": {"props": {"media.class": "Video/Source",
                                                                              "node.name": "v4l2"}}}
    removal = {"id": 51, "info": None}
    long_name = json.loads(json.dumps(sink))
    long_name["info"]["props"]["node.description"] = "a" + "\u0219" * 200
    for objects in ([sink, source, metadata], [metadata, sink], [sink, video, removal], [source], [long_name]):
        document = utf8(json.dumps(objects, separators=(",", ":")))
        write("pipewire_dump", b"\x00" + document)
        write("pipewire_dump", b"\x11" + document + b"\n" + utf8(json.dumps([removal])))

    desktop = raw_strings("tests/unit/launcher/desktop_entry.cpp")
    desktop.append("[Desktop Entry]\nType=Application\nName=Example\nExec=fixture\n")
    desktop.append("[Desktop Entry]\nType=Application\nName=Files\nName[ro]=Fișiere\n"
                   "Exec=/usr/bin/files --new-window %U\nIcon=folder\nActions=open;\n"
                   "Keywords=file;folder;\n\n[Desktop Action open]\nName=Open\nExec=files %f\n")
    for text in desktop:
        for selector in (0, 3, 7):
            write("desktop_entry", bytes([selector]) + utf8(text))

    for text in raw_strings("tests/unit/config/config.cpp"):
        write("config_text", b"\x00" + utf8(text))
    for chord in ("Mod+Space", "Mod+Shift+E", "Ctrl+Alt+Delete", "XF86AudioRaiseVolume", "Super+Alt+V",
                  "Mod+Shift+Ctrl+Alt+F12", "mod+space", "Mod++", ""):
        write("config_text", b"\x01" + utf8(chord))

    for expression in quoted_arguments("tests/unit/launcher/calculator.cpp", "evaluateCalculator"):
        write("calculator", expression)
    for expression in (b"sin(pi/2)", b"2^-1074", b"((((1))))", b"1e308*10", b"sqrt(-1)", b"5!"):
        write("calculator", expression)

    for body in quoted_arguments("tests/unit/services/notifications.cpp", "plainBody"):
        for selector in (0, 16, 0xFF):
            write("notification_text", bytes([selector]) + body)
    write("notification_text", b"\x05" + utf8("ășțîâ <i>ok</i> &amp;"))

    write("proc_files", b"some avg10=1.25 avg60=0.50 avg300=0.10 total=12345\n"
                        b"full avg10=0.00 avg60=0.00 avg300=0.00 total=0\n")
    write("proc_files", b"MemTotal:       16000000 kB\nMemFree:  100 kB\nMemAvailable:    8000000 kB\n")
    write("proc_files", b"MemTotal: 1 kB\nMemAvailable: 2 kB\n")
    write("proc_files", b"some avg10=100.01 avg60=0 total=0\n")

    # dbus_messages is generator-driven: byte 0 picks the reader (0-9; 0xC0 set means a random
    # signature), byte 1 the schema or domain, and the rest steer the generated values. The
    # seeds are deterministic pseudo-random streams for each reader.
    for reader in range(10):
        for variant in range(10 if reader < 2 else 4):
            stream = b""
            block = hashlib.sha256(bytes([reader, variant])).digest()
            while len(stream) < 512:
                stream += block
                block = hashlib.sha256(block).digest()
            write("dbus_messages", bytes([reader, variant]) + stream)
        write("dbus_messages", bytes([0xC0 | reader, 0]) + hashlib.sha256(bytes([reader])).digest() * 8)


def images():
    """Tiny PNG, JPEG and WebP seeds; needs Pillow, so it is skipped when Pillow is absent."""
    try:
        from PIL import Image
    except ImportError:
        print("Pillow is not installed; image seeds were not regenerated")
        return
    import io

    def pattern(mode, size):
        image = Image.new(mode, size)
        image.putdata([(x * 37 + y * 11) % 256 if mode in ("L", "P") else
                       tuple(((x + c) * 53 + y * 29) % 256 for c in range(len(mode)))
                       for y in range(size[1]) for x in range(size[0])])
        return image

    cases = [("RGBA", "PNG", {}), ("RGB", "PNG", {}), ("L", "PNG", {}), ("LA", "PNG", {}),
             ("P", "PNG", {}), ("RGBA", "PNG", {"interlace": 1}), ("I;16", "PNG", {}),
             ("RGB", "JPEG", {"quality": 80}), ("L", "JPEG", {"quality": 60}),
             ("RGB", "JPEG", {"progressive": True}), ("RGB", "WEBP", {"quality": 70}),
             ("RGBA", "WEBP", {"lossless": True}), ("RGBA", "WEBP", {"quality": 50})]
    for mode, kind, options in cases:
        for size in ((8, 8), (13, 7)):
            image = pattern(mode if mode != "I;16" else "L", size)
            if mode == "I;16":
                image = image.convert("I;16")
            out = io.BytesIO()
            image.save(out, kind, **options)
            for target in (b"\x07\x07", b"\x0f\x03", b"\x3f\x3f"):
                write("image_decoder", target + out.getvalue())


def svgs():
    for path in sorted((ROOT / "tests" / "fixtures" / "svg").glob("*.svg")):
        write("svg_document", b"\x10" + path.read_bytes())
    hostile = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><rect width="8" height="8" fill="red"/></svg>',
        '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink"><image xlink:href="file:///etc/hostname"/></svg>',
        '<svg xmlns="http://www.w3.org/2000/svg"><image href="https://example.invalid/a.png"/></svg>',
        '<svg xmlns="http://www.w3.org/2000/svg"><script>alert(1)</script></svg>',
        '<?xml version="1.0"?><!DOCTYPE svg [<!ENTITY a "aaaaaaaaaa"><!ENTITY b "&a;&a;&a;&a;&a;">]>'
        '<svg xmlns="http://www.w3.org/2000/svg"><text>&b;</text></svg>',
        '<svg xmlns="http://www.w3.org/2000/svg"><defs><g id="a"><use href="#a"/></g></defs><use href="#a"/></svg>',
        '<svg xmlns="http://www.w3.org/2000/svg">' + '<g>' * 70 + '</g>' * 70 + '</svg>',
        '<svg xmlns="http://www.w3.org/2000/svg"><style>rect{fill:url(http://example.invalid/x)}</style><rect/></svg>',
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1e30 1e30"><path d="M0 0L1e30 1e30Z" transform="matrix(1e9 0 0 1e9 0 0)"/></svg>',
        '<svg xmlns="http://www.w3.org/2000/svg"><linearGradient id="g" href="#g"/><rect fill="url(#g)" width="4" height="4"/></svg>',
    ]
    for document in hostile:
        for selector in (0x10, 0xFF):
            write("svg_document", bytes([selector]) + utf8(document))


def frame(payload):
    body = utf8(payload)
    return len(body).to_bytes(4, "little") + body


def ipc():
    hello = '{"id":1,"method":"hello","params":{"min":1,"max":1}}'
    requests = ['{"id":2,"method":"status","params":{}}', '{"id":3,"method":"echo","params":{"allow":true,"x":[1,2]}}',
                '{"id":4,"method":"echo","params":{}}', '{"id":5,"method":"secret","params":{}}',
                '{"id":6,"method":"missing","params":{}}', '{"id":7,"method":"hello","params":{"min":1,"max":1}}']
    write("ipc_frames", frame(hello))
    write("ipc_frames", frame(hello) + b"".join(frame(request) for request in requests))
    for request in requests:
        write("ipc_frames", frame(hello) + frame(request))
        write("ipc_frames", frame(request))
    write("ipc_frames", frame('{"id":1,"method":"hello","params":{"min":2,"max":3}}'))
    write("ipc_frames", frame('{"id":1,"method":"hello","params":{"min":3,"max":1}}'))
    write("ipc_frames", frame(hello) + b"\x00\x00\x00\x00")
    write("ipc_frames", frame(hello) + b"\xff\xff\xff\xff")
    write("ipc_frames", frame(hello) + frame('{"id":2,"method":"status"'))
    write("ipc_frames", frame(hello)[:6])


if __name__ == "__main__":
    main()
    ipc()
    images()
    svgs()
