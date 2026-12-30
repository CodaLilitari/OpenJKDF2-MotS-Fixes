#!/usr/bin/env python3
"""Compare saved RED cog-links pages with an OpenJedaii opening world. Works offline."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys


def require(condition, message):
    if not condition:
        raise ValueError(message)


def number(value, low=0, high=2**31 - 1):
    require(type(value) is int and low <= value <= high, "Invalid index or count")
    return value


def digest(value):
    require(isinstance(value, str) and re.fullmatch("[0-9a-f]{64}", value), "Expected a lowercase SHA-256")
    return value


def load(path, expected=None):
    with path.open("rb") as stream:
        raw = stream.read(16 * 1024 * 1024 + 1)
    require(len(raw) <= 16 * 1024 * 1024, "Report exceeds 16 MiB")
    if expected is not None:
        require(hashlib.sha256(raw).hexdigest() == digest(expected), "Game report digest differs")
    return json.loads(raw.decode("utf-8-sig"))


def red_rows(data):
    pages = data if isinstance(data, list) else [data]
    require(pages and all(isinstance(page, dict) for page in pages), "Missing RED pages")
    first, rows = pages[0], []
    require(first["command"] == "cog-links" and first["textEncoding"] == "ascii-byte-escape-v1",
            "Use RED cog-links reports")
    digest(first["inputSha256"])
    digest(first["bindingResourceRevision"])
    require(isinstance(first["archiveSha256"], list) and 1 <= len(first["archiveSha256"]) <= 16,
            "Missing RED archive order")
    for item in first["archiveSha256"]:
        digest(item)
    totals = ("total", "placedCogs", "typedInstances", "resolvedReferences", "nullReferences",
              "invalidReferences", "uncheckedReferences", "candidateEventLinks")
    if "positionalOnlyInstances" in first:
        totals += ("positionalOnlyInstances",)
    keys = totals + ("command", "textEncoding", "inputSha256", "bindingResourceRevision", "archiveSha256")
    for i, page in enumerate(pages):
        require(("positionalOnlyInstances" in page) == ("positionalOnlyInstances" in first),
                "RED positional counts missing on some pages")
        require(page["ok"] is True and number(page["schemaVersion"]) == 1 and
                all(page[k] == first[k] for k in keys), "RED page identity or totals changed")
        for k in totals:
            number(page[k])
        items = page["items"]
        require(isinstance(items, list) and len(items) <= 256 and number(page["offset"]) == len(rows),
                "Invalid or out-of-order RED page")
        rows.extend(items)
        if i + 1 < len(pages):
            require(items and number(page["nextOffset"]) == len(rows) < first["total"], "RED pagination gap")
        else:
            require(page["nextOffset"] is None and len(rows) == first["total"], "Incomplete RED report")

    instances, bindings = {}, {}
    for row in rows:
        slot = number(row["cog"], 0, first["placedCogs"] - 1)
        record = row["record"]
        if record == "instance":
            require(slot not in instances and isinstance(row["script"], str) and 1 <= len(row["script"]) <= 1024
                    and isinstance(row["status"], str) and 1 <= len(row["status"]) <= 64, "Bad RED instance")
            positional = row.get("positionalOnly", False)
            require(type(positional) is bool and positional == (row["status"] == "typed" and "schemaIssue" in row),
                    "Inconsistent RED positional inspection")
            if "schemaIssue" in row:
                issue = row["schemaIssue"]
                require(isinstance(issue, dict) and isinstance(issue["code"], str)
                        and 1 <= len(issue["code"]) <= 128, "Invalid RED schema issue")
                number(issue["total"], 1)
                if issue["line"] is not None:
                    number(issue["line"], 1)
            instances[slot] = row
        elif record == "binding":
            key = slot, number(row["parameter"])
            require(key not in bindings and row["status"] in ("level", "null"), "Unresolved or duplicate binding")
            require(row["kind"] in ("thing", "sector", "surface", "cog")
                    and type(row["eventLinkCandidate"]) is bool, "Invalid RED reference")
            require((row["status"] == "null") == (row["index"] == -1), "Inconsistent RED null reference")
            link = number(row["effectiveLinkId"], -(2**31))
            # For a resolved Indy map target, nolink suppresses registration.
            # A zero mask still registers the link but filters all events.
            registration = row["status"] == "level" and row["kind"] != "cog" and link >= 0
            bindings[key] = (row["kind"], number(row["index"], -1), link, number(row["effectiveMask"], 0, 0xffffffff),
                             row["eventLinkCandidate"], registration)
        else:
            require(record == "messageDeclaration", "Unknown RED record")
    typed = {s for s, row in instances.items() if row["status"] == "typed"}
    require(len(instances) == first["placedCogs"] and len(typed) == first["typedInstances"]
            and all(key[0] in typed for key in bindings), "RED instance counts differ")
    require(sum(bool(row.get("positionalOnly")) for row in instances.values()) == first.get("positionalOnlyInstances", 0),
            "RED positional count differs")
    require(first["invalidReferences"] == first["uncheckedReferences"] == 0, "Resolve unchecked or invalid references")
    require(len(bindings) == first["resolvedReferences"] + first["nullReferences"]
            and sum(v[1] == -1 for v in bindings.values()) == first["nullReferences"]
            and sum(v[4] for v in bindings.values()) == first["candidateEventLinks"], "RED reference counts differ")
    return first, instances, typed, bindings


def world_rows(world):
    require(number(world["version"]) == 1 and isinstance(world["level"], str), "Unexpected game report")
    for key in ("binarySha256", "moduleSha256"):
        digest(world[key])
    if world["levelSha256"] is not None:
        digest(world["levelSha256"])
    instances = world["instances"]
    size = number(world["worldSlots"], 0, 1024)
    require(isinstance(instances, list) and len(instances) == size, "Incomplete game report")
    found, registered = {}, 0
    for slot, row in enumerate(instances):
        require(number(row["slot"]) == slot and number(row["worldSlots"]) == size, "Game slot order changed")
        params = number(row["parameterCount"], 0, 256)
        require(isinstance(row["script"], str) and 1 <= len(row["script"]) <= 64
                and isinstance(row["references"], list), "Malformed game instance")
        last = -1
        for ref in row["references"]:
            last = number(ref["parameter"], last + 1, params - 1)
            kind, inserted = ref["kind"], ref["registered"]
            require(kind in ("thing", "sector", "surface", "cog") and type(inserted) is bool,
                    "Invalid game reference")
            value = number(ref["value"], -(2**31))
            link = number(ref["linkId"], -(2**31))
            mask = number(ref["mask"], 0, 0xffffffff)
            require(not inserted or (link >= 0 and value >= 0 and kind != "cog"), "Invalid game link")
            require(ref["eventCandidate"] is (inserted and mask != 0), "Invalid game event flag")
            registered += inserted
            found[slot, last] = kind, value, link, mask, ref["eventCandidate"], inserted
    require(len(found) == number(world["references"], 0, 8192)
            and registered == number(world["registered"])
            and sum(v[4] for v in found.values()) == number(world["eventCandidates"]), "Game link totals differ")
    return instances, found


def red_name(text):
    # OpenJedaii decodes script name bytes as Latin-1. Mirror RED's escaping and fold ASCII only.
    return "".join("\\\\" if b == 92 else chr(b) if 32 <= b < 127 else f"\\x{b:02X}"
                   for b in text.encode("latin-1")).lower()


def compare(data, world):
    header, placed, typed, wanted = red_rows(data)
    instances, live = world_rows(world)
    differences = []
    for slot, row in sorted(placed.items()):
        if slot >= len(instances):
            differences.append({"cog": slot, "field": "missingSlot"})
            continue
        other = instances[slot]
        if row["script"].lower() != red_name(other["script"]):
            differences.append({"cog": slot, "field": "script", "red": row["script"], "game": other["script"]})
        if slot in typed and not (number(row["expectedParameters"]) == other["parameterCount"]
                                  == number(row["actualParameters"])):
            differences.append({"cog": slot, "field": "parameterCount", "red": row["actualParameters"],
                                "expected": row["expectedParameters"], "game": other["parameterCount"]})

    fields = ("kind", "index", "linkId", "mask", "eventCandidate", "registered")
    matched = registrations = candidates = 0
    for key in sorted(set(wanted) | {k for k in live if k[0] in typed}):
        left, right = wanted.get(key), live.get(key)
        if left == right:
            matched += 1
            candidates += right[4]
            registrations += right[5]
        else:
            differences.append({"cog": key[0], "parameter": key[1],
                                "red": dict(zip(fields, left)) if left else None,
                                "game": dict(zip(fields, right)) if right else None})

    untyped = placed.keys() - typed
    positional = {slot for slot in typed if placed[slot].get("positionalOnly")}

    def details(slots, *, include_status):
        result = []
        for slot in sorted(slots)[:32]:
            row = placed[slot]
            detail = {"cog": slot, "script": row["script"],
                      "references": len(instances[slot]["references"]) if slot < len(instances) else None}
            if include_status:
                detail["status"] = row["status"]
            if "schemaIssue" in row:
                detail["schemaIssue"] = {key: row["schemaIssue"][key] for key in ("code", "line", "total")}
            result.append(detail)
        return result

    status = "mismatch" if differences else "partial" if untyped else "match"
    return {"ok": status == "match", "status": status, "level": world["level"],
            "ndySha256": header["inputSha256"], "levelSha256": world["levelSha256"],
            "placedCogs": len(placed), "typedInstances": len(typed), "untypedInstances": len(untyped),
            "positionalOnlyInstances": len(positional),
            "positionalOnlyReferences": sum(k[0] in positional for k in live),
            "positionalOnly": details(positional, include_status=False),
            "untypedReferences": sum(k[0] in untyped for k in live), "untyped": details(untyped, include_status=True),
            "extraWorldSlots": max(0, len(instances) - len(placed)),
            "matchedReferences": matched, "matchedRegistrations": registrations, "matchedEventCandidates": candidates,
            "differenceCount": len(differences), "differences": differences[:32],
            "handlerDeliveryVerified": False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, required=True, help="Private cog-links.json from the player or indy_run")
    parser.add_argument("--sha256", required=True, help="SHA-256 from the game's cogLinks receipt")
    parser.add_argument("--red", type=Path, required=True, help="One full RED report or a JSON array of ordered pages")
    args = parser.parse_args()
    try:
        world = load(args.game, args.sha256)
        report = compare(load(args.red), world)
        report["gameReportSha256"] = args.sha256
        code = {"match": 0, "mismatch": 1, "partial": 3}[report["status"]]
    except (OSError, TypeError, ValueError, KeyError, RecursionError) as exc:
        report = {"ok": False, "status": "invalid", "error": str(exc)[:200]}
        code = 2
    print(json.dumps(report, indent=2))
    return code


if __name__ == "__main__":
    sys.exit(main())
