"""Summarize a tq_bench CSV as Markdown. Requires Python 3.9 or newer."""

import csv
import sys
from collections import defaultdict
from statistics import median


NAMES = {
    "tailquant": "TailQuant",
    "apache_tdigest": "Apache t-digest",
    "apache_kll": "Apache KLL",
}
DISTRIBUTIONS = ("uniform", "normal", "exponential", "lognormal", "bimodal")
ORDERS = ("random", "ascending", "descending")


def load(path):
    groups = defaultdict(lambda: defaultdict(list))
    with open(path, encoding="utf-8-sig", newline="") as stream:
        for row in csv.DictReader(stream):
            if row["engine"] not in NAMES or None in row or None in row.values():
                raise ValueError("Unexpected engine or incomplete CSV row")
            profile = (row["engine"], int(row["parameter"]))
            groups[profile][row["distribution"], row["order"]].append(row)
    if not groups:
        raise ValueError("Empty benchmark")

    has_synthetic = any(any(key[0] in DISTRIBUTIONS for key in data) for data in groups.values())
    expected = {(d, order) for d in DISTRIBUTIONS for order in ORDERS} if has_synthetic else set()
    if any(("file", "original") in data for data in groups.values()):
        expected.add(("file", "original"))
    reference = {}
    trial_counts = set()
    for engine, data in groups.items():
        if set(data) != expected:
            raise ValueError(f"Incomplete workload set for {engine}")
        for key, runs in data.items():
            trial_counts.add(len(runs))
            if sorted(int(r["trial"]) for r in runs) != list(range(1, len(runs) + 1)):
                raise ValueError(f"Missing or duplicate trials for {key}")
            for r in runs:
                inputs = (r["n"], r["queries"], r["seed"], r["exact_p999"])
                if reference.setdefault((key, r["trial"]), inputs) != inputs:
                    raise ValueError(f"Engines received different inputs for {key}")
    if len(trial_counts) != 1:
        raise ValueError("Unequal trial counts")
    return {key: groups[key] for key in sorted(groups, key=lambda k: (list(NAMES).index(k[0]), k[1]))}


def label(profile):
    engine, parameter = profile
    return f"{NAMES[engine]} ({parameter})"


def table(columns, rows):
    print("| " + " | ".join(columns) + " |")
    print("|:---|" + "---:|" * (len(columns) - 1))
    for row in rows:
        print("| " + " | ".join(map(str, row)) + " |")
    print()


def fmt(number):
    return f"{number:,.2f}".rstrip("0").rstrip(".")


def report(groups):
    first = next(iter(groups.values()))
    if ("file", "original") in first:
        print("### Recorded stream\n")
        rows = []
        for engine, cases in groups.items():
            runs = cases["file", "original"]
            def mid(key):
                return median(float(r[key]) for r in runs)

            rows.append([label(engine), f'{mid("estimate_p999"):,.2f}', f'{mid("abs_0.999"):,.2f}',
                         fmt(mid("rank_0.999") * 1e6), f'{mid("build_mps"):.2f}', fmt(mid("snapshot_bytes"))])
        reference = float(first["file", "original"][0]["exact_p999"])
        print(f"The nearest-rank p99.9 is {reference:,.8f}.\n")
        table(["Implementation", "p99.9", "Abs. error", "Rank error (ppm)", "Build (M/s)", "Bytes"], rows)

    if not any(key[0] in DISTRIBUTIONS for key in first):
        return
    print("### Synthetic streams\n")
    rows = []
    synthetic = {}
    for engine, cases in groups.items():
        runs = {key: batch for key, batch in cases.items() if key[0] in DISTRIBUTIONS}
        synthetic[engine] = [row for batch in runs.values() for row in batch]

        def rate(metric, order=None):
            return median(median(float(row[metric]) for row in batch)
                          for (_, mode), batch in runs.items() if not order or mode == order)

        rates = [rate("build_mps", order) for order in ORDERS]
        rates.append(rate("query_mps"))
        sizes = [int(row["snapshot_bytes"]) for row in synthetic[engine]]
        rows.append([label(engine), *(f"{v:.2f}" for v in rates), fmt(median(sizes))])
    table(["Implementation", "Random", "Ascending", "Descending", "Queries", "Bytes"], rows)

    keys = [key for key in next(iter(synthetic.values()))[0] if key.startswith("rank_")]
    labels = [f"p{float(key[5:]) * 100:g}" for key in keys]
    for statistic, aggregate in [("Median", median), ("Maximum", max)]:
        print(f"### {statistic} rank error (ppm)\n")
        rows = []
        for engine, runs in synthetic.items():
            errors = [aggregate(float(row[key]) for row in runs) * 1e6 for key in keys]
            rows.append([label(engine), *map(fmt, errors)])
        table(["Implementation", *labels], rows)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: python3 bench/report.py run.csv")
    report(load(sys.argv[1]))
