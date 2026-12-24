"""Extract BTCUSDT trade values in USDT from a verified Binance spot archive."""

import argparse
import csv
import hashlib
import io
import tempfile
import zipfile
from decimal import Decimal, InvalidOperation
from pathlib import Path


ARCHIVES = {
    "2024-01-01": (
        "a312617d895cdae43a58551f05fc9bc6b97285fab2e5d0daf774b4fb61e0a0c0",
        1_114_623,
    ),
    "2024-01-02": (
        "6d9d1e804adcc63109dd813e9604c8a8e31da909e5caedd4880f2a2a48a22a7b",
        2_247_532,
    ),
    "2024-01-03": (
        "6c9f34d8ca9c7d0f623d713a23cfe35fe2903905f8129efee8ffc1cd355539f0",
        2_658_041,
    ),
}


def extract(source, output, date="2024-01-01"):
    expected_hash, expected_count = ARCHIVES[date]
    member_name = f"BTCUSDT-trades-{date}.csv"
    digest = hashlib.sha256()
    while chunk := source.read(1024 * 1024):
        digest.update(chunk)
    if digest.hexdigest() != expected_hash:
        raise ValueError(f"SHA-256 mismatch for {source.name}. Expected {expected_hash}.")

    count = 0
    with zipfile.ZipFile(source) as archive, archive.open(member_name) as member:
        rows = csv.reader(io.TextIOWrapper(member, encoding="ascii", newline=""))
        for count, row in enumerate(rows, 1):
            try:
                amount = Decimal(row[3])
            except (IndexError, InvalidOperation) as exc:
                raise ValueError(f"Missing or invalid quoteQty at row {count}") from exc
            if not amount.is_finite() or amount <= 0:
                raise ValueError(f"Expected a finite positive quoteQty at row {count}")
            output.write(row[3] + "\n")
    if count != expected_count:
        raise ValueError(f"Expected {expected_count:,} trades, found {count:,}")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="BTCUSDT-trades-YYYY-MM-DD.zip")
    parser.add_argument("output", type=Path, help="text file for one quoteQty per line")
    parser.add_argument("--date", choices=ARCHIVES, default="2024-01-01",
                        help="archive date (default: 2024-01-01)")
    args = parser.parse_args()
    if args.archive.resolve() == args.output.resolve():
        parser.error("Choose an output file different from the archive")

    try:
        with tempfile.TemporaryDirectory(dir=args.output.parent) as work:
            path = Path(work) / "trades.txt"
            with args.archive.open("rb") as source, path.open(
                "w", encoding="ascii", newline="\n"
            ) as output:
                count = extract(source, output, args.date)
            path.replace(args.output)
    except (OSError, ValueError, KeyError, csv.Error, zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    print(f"Wrote {count:,} trades to {args.output}")


if __name__ == "__main__":
    main()
