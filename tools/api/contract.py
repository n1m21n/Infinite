#!/usr/bin/env python3
"""The promise to scripts already written: what a command took yesterday it takes tomorrow.

  tools/api/contract.py             compare docs/api/commands.json with docs/api/contract.json; fails on a broken promise
  tools/api/contract.py --write     accept what was added, and write docs/api/REFERENCE.md

Adding a command, an optional argument or a choice is fine. Removing or renaming one, making an argument required or
changing its type is not, unless the command's old name still works (`renamed` in commands.json, see ApiRegistry.cpp)
or the first number of the contract version went up (kContract in ApiRegistry.h)."""
import argparse, json, pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
COMMANDS, CONTRACT, REFERENCE = (ROOT / "docs/api" / n for n in ("commands.json", "contract.json", "REFERENCE.md"))


def promise(table):
    return {c["name"]: {a["name"]: {"type": a["type"], "required": a["required"], **({"choices": a["choices"]} if "choices" in a else {})}
                        for a in c["args"]} for c in table["commands"]}


def broken(old, new, renamed):
    out = []
    for name, args in old.items():
        now = new.get(name, new.get(renamed.get(name, {}).get("to")))   # a command without arguments is {}, not missing
        if now is None:
            out.append(f"{name}: gone, and no other command answers to the name")
            continue
        for a, was in args.items():
            if a not in now:
                out.append(f"{name}: no longer takes '{a}'")
            elif was["type"] not in (now[a]["type"], "any") and now[a]["type"] != "any":
                out.append(f"{name}: '{a}' was {was['type']}, is {now[a]['type']}")
            elif now[a]["required"] and not was["required"]:
                out.append(f"{name}: '{a}' has become required")
            elif lost := set(was.get("choices", [])) - set(now[a].get("choices", was.get("choices", []))):
                out.append(f"{name}: '{a}' no longer takes {', '.join(sorted(lost))}")
        out += [f"{name}: '{a}' is new and required" for a in now if a not in args and now[a]["required"]]
    return out


def reference(table):
    areas = {}
    for c in table["commands"]:
        areas.setdefault(c["area"], []).append(c)
    clean = lambda s: str(s).replace("|", "\\|").replace("\n", " ")
    out = ["# Infinite API", "", f"Contract {table.get('contract', '1.0')}, {len(table['commands'])} commands. Written by `tools/api/contract.py --write`; "
           "the same text comes from `infinite api.help name=<command>`.", "",
           " · ".join(f"[{a}](#{a})" for a in sorted(areas))]
    for area in sorted(areas):
        out += ["", f"## {area}"]
        for c in sorted(areas[area], key=lambda c: c["name"]):
            marks = [m for m in ("changes the patch" if c["edits"] else "", "" if c["cost"] == "instant" else c["cost"]) if m]
            out += ["", f"### {c['name']}", "", c["about"] + (f" ({', '.join(marks)})" if marks else "")]
            if c["args"]:
                out += ["", "| argument | type | |", "|---|---|---|"]
            for a in c["args"]:
                kind = " / ".join(map(str, a["choices"])) if "choices" in a else a["type"]
                if "range" in a:
                    kind += f" {a['range'][0]:g} to {a['range'][1]:g}"
                note = "; ".join(x for x in ("needed" if a["required"] else "", f"default {a['default']}" if "default" in a else "", a.get("about", "")) if x)
                out.append(f"| `{a['name']}` | {clean(kind)} | {clean(note)} |")
            if c.get("returns"):
                out += ["", "Answers: " + c["returns"]]
            if c.get("example"):
                out += ["", "```json", json.dumps(c["example"]["params"]), "```"]
    for old, to in sorted(table.get("renamed", {}).items()):
        out += [""] * (old == min(table["renamed"])) + ["## Old names that still work", ""] * (old == min(table["renamed"])) + [f"- `{old}` is now `{to['to']}` (since {to['since']})"]
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--write", action="store_true")
    write = ap.parse_args().write
    table = json.loads(COMMANDS.read_text())
    version, new = table.get("contract", "1.0"), promise(table)
    was = json.loads(CONTRACT.read_text()) if CONTRACT.exists() else {"version": version, "commands": {}}
    bad = broken(was["commands"], new, table.get("renamed", {}))
    if bad and version.split(".")[0] == was["version"].split(".")[0]:
        print("\n".join(bad))
        sys.exit(f"{len(bad)} broken promises to scripts written for contract {was['version']}")
    if write:
        CONTRACT.write_text(json.dumps({"version": version, "commands": new}, indent=0, sort_keys=True) + "\n")
        REFERENCE.write_text(reference(table))
    print(f"contract {version}: {len(new)} commands, {len(set(new) - set(was['commands']))} new, {len(bad)} broken")


if __name__ == "__main__":
    main()
