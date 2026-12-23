"""Extract BTCUSDT trade values in USDT from the Binance spot archive for 2024-01-01."""

import argparse
import csv
import hashlib
import io
import tempfile
import zipfile
from decimal import Decimal, InvalidOperation
from pathlib import Path


MEMBER = "BTCUSDT-trades-2024-01-01.csv"
SHA256 = "a312617d895cdae43a58551f05fc9bc6b97285fab2e5d0daf774b4fb61e0a0c0"
TRADES = 1_114_623


def extract(source, output):
    digest = hashlib.sha256()
    while chunk := source.read(1024 * 1024):
        digest.update(chunk)
    if digest.hexdigest() != SHA256:
        raise ValueError(f"SHA-256 mismatch for {source.name}. Expected {SHA256}.")

    count = 0
    with zipfile.ZipFile(source) as archive, archive.open(MEMBER) as member:
        rows = csv.reader(io.TextIOWrapper(member, encoding="ascii", newline=""))
        for count, row in enumerate(rows, 1):
            try:
                amount = Decimal(row[3])
            except (IndexError, InvalidOperation) as exc:
                raise ValueError(f"Missing or invalid quoteQty at row {count}") from exc
            if not amount.is_finite() or amount <= 0:
                raise ValueError(f"Expected a finite positive quoteQty at row {count}")
            output.write(row[3] + "\n")
    if count != TRADES:
        raise ValueError(f"Expected {TRADES:,} trades, found {count:,}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="BTCUSDT-trades-2024-01-01.zip")
    parser.add_argument("output", type=Path, help="text file for one quoteQty per line")
    args = parser.parse_args()
    if args.archive.resolve() == args.output.resolve():
        parser.error("Choose an output file different from the archive")

    try:
        with tempfile.TemporaryDirectory(dir=args.output.parent) as work:
            path = Path(work) / "trades.txt"
            with args.archive.open("rb") as source, path.open(
                "w", encoding="ascii", newline="\n"
            ) as output:
                extract(source, output)
            path.replace(args.output)
    except (OSError, ValueError, KeyError, csv.Error, zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    print(f"Wrote {TRADES:,} trades to {args.output}")


if __name__ == "__main__":
    main()
