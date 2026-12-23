"""Turn tq_bench CSV into the tables used in the project README (Python 3.9+)."""

import csv
import sys
from collections import defaultdict
from statistics import median


def load(path):
    groups = defaultdict(lambda: defaultdict(list))
    configs = set()
    with open(path, encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            configs.add((row["n"], row["budget"]))
            groups[row["engine"]][row["distribution"], row["order"]].append(row)
    if len(configs) != 1:
        raise ValueError("Expected one sample count and one compression setting")
    trials = {tuple(sorted(int(r["trial"]) for r in rows))
              for cases in groups.values() for rows in cases.values()}
    if len(trials) != 1 or not all(len(cases) == 15 for cases in groups.values()):
        raise ValueError("Incomplete run. Expected the same trials for all 15 workloads")
    return groups


def table(columns, rows):
    print("| " + " | ".join(columns) + " |")
    print("|:---|" + "---:|" * (len(columns) - 1))
    for row in rows:
        print("| " + " | ".join(map(str, row)) + " |")
    print()


def report(groups):
    engines = sorted(groups, reverse=True)
    names = {"tailquant": "TailQuant", "baseline": "TDigest"}
    rows = []
    for engine in engines:
        cases = groups[engine]
        def rate(metric, order=None):
            return median(median(float(r[metric]) for r in runs)
                          for (_, mode), runs in cases.items() if not order or mode == order)

        rates = [rate("build_mps", order) for order in ("random", "ascending", "descending")]
        rates.append(rate("query_mps"))
        rows.append([names[engine]] + [f"{value:.2f}" for value in rates])
    table(["Engine", "Random", "Ascending", "Descending", "Queries"], rows)

    sample = next(iter(next(iter(groups.values())).values()))[0]
    for reduce in (max, median):
        rows = []
        for engine in engines:
            results = [runs[0] for runs in groups[engine].values()]
            errors = [reduce(float(r[key]) for r in results) * 1e6
                      for key in sample if key.startswith("rank_")]
            rows.append([names[engine]] + [f"{e:.2f}".rstrip("0").rstrip(".") for e in errors])
        print(f"{reduce.__name__.title()} rank error in ppm\n")
        labels = [f"p{float(k[5:]) * 100:g}" for k in sample if k.startswith("rank_")]
        table(["Engine"] + labels, rows)

    rows = []
    for engine in engines:
        results = [runs[0] for runs in groups[engine].values()]
        def bounds(key):
            values = [int(r[key]) for r in results]
            low, high = min(values), max(values)
            return low if low == high else f"{low}-{high}"

        released = bounds("released_bytes") if results[0].get("released_bytes") else "n/a"
        rows.append([names[engine], bounds("centroids"), bounds("retained_bytes"),
                     released, bounds("snapshot_bytes")])
    table(["Engine", "Centroids", "Reserved bytes", "After release", "Snapshot bytes"], rows)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: python3 bench/report.py run.csv")
    report(load(sys.argv[1]))
