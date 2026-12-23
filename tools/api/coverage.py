#!/usr/bin/env python3
"""The ruler: how much of Infinite an agent can do by command, per department.

  tools/api/coverage.py             one line per department and the total
  tools/api/coverage.py --missing field      what is left in one department
  tools/api/coverage.py --write     store the score in tools/api/baseline.json
  tools/api/coverage.py --check     exit 1 if a department fell below the stored score (for CI)

The action list comes from the source (actions.py) plus typed.txt; covers.txt says which command does each one.
Every command named there must exist: in the registry (docs/api/commands.json) once a family has moved to it."""
import argparse, json, pathlib, re, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import actions

HERE = actions.ROOT / "tools/api"
BASE = HERE / "baseline.json"


def rules():
    out = []
    for row in (HERE / "covers.txt").read_text().splitlines():
        if row.strip() and not row.startswith("#"):
            pattern, command = row.rsplit("=>", 1)
            out.append((re.compile(pattern.strip()), command.strip()))
    return out


def known_commands():
    """Every command the app answers: the registry when it has been exported, and the handlers' own names."""
    names = set()
    reg = actions.ROOT / "docs/api/commands.json"
    if reg.exists():
        names |= {c["name"] for c in json.loads(reg.read_text())["commands"]}
    for path in (actions.APP / "graph").glob("Rpc*.cpp"):
        names |= set(re.findall(r'method [!=]= "(\w+)"', path.read_text()))
    return names


def score():
    rows, table = rules(), {d: {"done": [], "missing": []} for d in actions.DEPARTMENTS}
    commands, unknown = known_commands(), set()
    def put(dept, action, label, command):
        if command == "-":
            return
        if command and re.split(r"[:.]", command)[0] not in commands and command not in commands:
            unknown.add(command)
        table[dept]["done" if command else "missing"].append((action, label, command))
    for action, dept, _, label, _ in actions.every():
        put(dept, action, label, next((c for p, c in rows if p.search(action)), ""))
    for row in (HERE / "typed.txt").read_text().splitlines():
        if row.strip() and not row.startswith("#"):
            dept, what, command = [w.strip() for w in row.split("|")]
            put(dept, "typed." + what, what, command or next((c for p, c in rows if p.search("typed." + what)), ""))
    return table, unknown


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--missing", metavar="DEPT")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    table, unknown = score()
    if a.missing:
        for action, label, _ in table[a.missing]["missing"]:
            print(f"{label:44} {action}")
        return 0
    now = {d: [len(t["done"]), len(t["done"]) + len(t["missing"])] for d, t in table.items()}
    done, total = (sum(v[i] for v in now.values()) for i in (0, 1))
    if a.json:
        print(json.dumps({"departments": now, "done": done, "total": total}))
    else:
        for d, (n, of) in now.items():
            print(f"{d:12} {n:4} of {of:4}  {100 * n // max(1, of):3} %")
        print(f"{'all':12} {done:4} of {total:4}  {100 * done // max(1, total):3} %")
    for c in sorted(unknown):
        print(f"covers.txt / typed.txt name a command that does not exist: {c}", file=sys.stderr)
    bad = bool(unknown)
    if a.check:
        for d, (n, of) in json.loads(BASE.read_text())["departments"].items():
            left, was = now[d][1] - now[d][0], of - n
            if left > was:
                print(f"{d}: {left} actions have no command, was {was}. Give the new action a command and list it in "
                      f"tools/api/covers.txt (see --missing {d})", file=sys.stderr)
                bad = True
    if a.write:
        BASE.write_text(json.dumps({"departments": now, "done": done, "total": total}, indent=1) + "\n")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
