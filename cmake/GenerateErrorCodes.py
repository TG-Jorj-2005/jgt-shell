"""Generate the public C++ error catalogue from the checked-in JSON source."""

import json
from pathlib import Path
import re
import sys


def main():
    source, output = map(Path, sys.argv[1:])
    catalogue = json.loads(source.read_text(encoding="utf-8"))
    if catalogue["schema"] != "jgt.errors.v2":
        raise ValueError("Unsupported error catalogue schema")

    severity = {"info": "Info", "warning": "Warning", "error": "Error", "fatal": "Fatal"}
    certainty = {"confirmed": "Confirmed", "suspected": "Suspected"}
    identifiers = set()
    members = []
    entries = []
    for entry in catalogue["errors"]:
        identifier = entry["id"]
        area = entry["area"]
        number = entry["number"]
        if (not re.fullmatch(r"[A-Z]+", area) or type(number) is not int
                or not 1 <= number <= 999 or identifier != f"JGT-{area}-{number:03}"
                or identifier in identifiers):
            raise ValueError(f"Invalid or duplicate error ID: {identifier}")
        identifiers.add(identifier)
        member = f"{area}_{number:03}"
        members.append(f"    {member},")
        text = ", ".join(json.dumps(entry[key], ensure_ascii=False)
                         for key in ("title", "impact", "subsystem", "action", "recovery", "anchor"))
        entries.append(
            f'    {{ErrorCode::{member}, "{identifier}", Severity::{severity[entry["severity"]]},'
            f' {text}, Certainty::{certainty[entry["certainty"]]}}},'
        )
    if not members or len(members) >= 65535:
        raise ValueError("Error catalogue size does not fit the generated enum")

    enum_members = "\n".join(members)
    definitions = "\n".join(entries)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(f"""// Generated from error_catalogue.json. Do not edit.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace jgt {{

enum class Severity {{ Info, Warning, Error, Fatal }};
enum class Certainty {{ Confirmed, Suspected }};
enum class ErrorCode : std::uint16_t {{
{enum_members}
}};

struct ErrorInfo {{
    ErrorCode code;
    std::string_view id;
    Severity severity;
    std::string_view title;
    std::string_view impact;
    std::string_view subsystem;
    std::string_view action;
    std::string_view recovery;
    std::string_view anchor;
    Certainty certainty;
}};

inline constexpr std::array<ErrorInfo, {len(entries)}> errorCatalogue{{{{
{definitions}
}}}};

constexpr const ErrorInfo* errorInfo(ErrorCode code) noexcept {{
    const auto index = static_cast<std::size_t>(code);
    return index < errorCatalogue.size() ? &errorCatalogue[index] : nullptr;
}}

constexpr std::optional<ErrorCode> errorCodeFromId(std::string_view id) noexcept {{
    for (const auto& entry : errorCatalogue) {{
        if (entry.id == id) return entry.code;
    }}
    return std::nullopt;
}}

}} // namespace jgt
""", encoding="utf-8")


if __name__ == "__main__":
    main()
