"""The lead's takedown CSV -> beat_clips.json "pairs" (doc 95 s4). Usage: python csv_to_pairs.py <csv> <beat_clips.json> [--write]
Prints the entries and every problem; writes only with --write (the existing beats / events sections are kept byte-for-byte in
meaning; the file is re-serialised with 2-space indent like the original)."""
import csv
import json
import sys

ROOT = "/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Takedowns/"
# On-disk PSIA names (case as shipped): stand_*, Walk_*, Run_*.
PSIA_APPROACH = {"stand": "stand", "walk": "Walk", "run": "Run"}
SIDE = {"front": "F", "back": "B", "left": "L", "right": "R"}
ENDS = {"ground", "kneeling", "standing", "ragdoll"}


def clean(cell):
    return (cell or "").strip().strip('"').strip()


def split_list(cell):
    return [p.strip() for p in clean(cell).split(",") if p.strip()]


def main():
    src, dst = sys.argv[1], sys.argv[2]
    problems, entries = [], []
    with open(src, newline="", encoding="utf-8-sig") as f:
        for n, row in enumerate(csv.DictReader(f), start=2):
            a, s = clean(row["approach"]).lower(), clean(row["side"]).lower()
            where = f"row {n} ({a} {s})"
            if a not in PSIA_APPROACH or s not in SIDE:
                problems.append(f"{where}: approach/side not recognised")
                continue
            strikes, contacts = split_list(row["strike"]), split_list(row["contact"])
            try:
                secs = [float(c) for c in contacts]
            except ValueError:
                problems.append(f"{where}: contact {row['contact']!r} is not numbers")
                continue
            if not secs:
                problems.append(f"{where}: contact is blank")
                continue
            if len(strikes) != len(secs):
                problems.append(f"{where}: {len(strikes)} strike(s) but {len(secs)} contact time(s)")
            if secs != sorted(secs) or len(set(secs)) != len(secs):
                problems.append(f"{where}: contact times not in increasing order")
            ve, ae = clean(row["victim_ends"]).lower(), clean(row["attacker_ends"]).lower()
            for k, v in (("victim_ends", ve), ("attacker_ends", ae)):
                if v not in ENDS:
                    problems.append(f"{where}: {k} {v!r} not one of {sorted(ENDS)}")
            label = clean(row["label"])
            label = label[:1].upper() + label[1:]
            psia_name = f"PSIA_M_relaxed_takedown_{PSIA_APPROACH[a]}_{SIDE[s]}"
            e = {"id": f"takedown_{a}_{s}", "label": label, "strike": ", ".join(strikes),
                 "psia": f"{ROOT}{psia_name}.{psia_name}", "direction": s, "entry": a,
                 "contactSeconds": secs[0], "victimEnds": ve, "attackerEnds": ae,
                 "hits": [{"strike": st, "seconds": sec} for st, sec in zip(strikes, secs)],
                 "notes": clean(row.get("notes"))}
            entries.append(e)
    # duplicates of the same timing on different rows (copy-paste check)
    seen = {}
    for e in entries:
        key = tuple(h["seconds"] for h in e["hits"])
        if key in seen:
            problems.append(f"{e['id']}: contact times {list(key)} are identical to {seen[key]} - copy-paste? please confirm")
        seen.setdefault(key, e["id"])
    order = {"front": 0, "back": 1, "left": 2, "right": 3}
    entries.sort(key=lambda e: (["stand", "walk", "run"].index(e["entry"]), order[e["direction"]]))
    print(json.dumps(entries, indent=2))
    print("PROBLEMS:" if problems else "PROBLEMS: none")
    for p in problems:
        print("  - " + p)
    if "--write" in sys.argv:
        with open(dst, encoding="utf-8") as f:
            data = json.load(f)
        data["pairs"] = {"takedown": entries}
        with open(dst, "w", encoding="utf-8", newline="\n") as f:
            json.dump(data, f, indent=2, ensure_ascii=False)
            f.write("\n")
        print("written", dst)


if __name__ == "__main__":
    main()
