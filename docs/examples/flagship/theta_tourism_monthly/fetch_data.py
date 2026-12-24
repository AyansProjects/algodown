"""Rebuild the E3 CSV from its pinned source. Network use requires --download. MIT."""
import argparse
import csv
import hashlib
from io import BytesIO, StringIO
import json
import math
from pathlib import Path
import re
from urllib.request import build_opener, HTTPRedirectHandler
from zipfile import ZipFile

DOI = "10.5281/zenodo.4656096"
RECORD = "https://zenodo.org/api/records/4656096"
ARCHIVE = "tourism_monthly_dataset.zip"
MD5 = "7b9a152b2736aff87bb5155f6a650693"
MAX_BYTES = 5 * 1024 * 1024
CSV = Path(__file__).with_name("tourism_monthly_50.csv")


def require(ok, message):
    if not ok:
        raise ValueError(message)


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def read_url(url, limit):
    with build_opener(NoRedirect).open(url, timeout=60) as response:
        require(response.status == 200, f"HTTP {response.status}")
        size = response.headers.get("Content-Length")
        if size:
            require(int(size) <= limit, f"declared size exceeds {limit}")
        blob = response.read(limit)
        require(len(blob) < limit, f"response hit {limit} byte cap")
        return blob


def verify_record(record):
    meta = record["metadata"]
    require(record["doi"] == DOI, f"unexpected DOI {record['doi']}")
    require(meta["title"] == "Tourism Monthly Dataset", f"unexpected title {meta['title']}")
    require("Godahewa" in meta["creators"][0]["name"], f"unexpected authors {meta['creators']}")
    require(meta["license"]["id"].lower() == "cc-by-4.0", f"unexpected licence {meta['license']}")
    files = [entry for entry in record["files"] if entry["key"] == ARCHIVE]
    require(len(files) == 1, f"expected one {ARCHIVE}")
    entry = files[0]
    require(entry["checksum"] == "md5:" + MD5, f"record checksum {entry['checksum']}")
    require(0 < entry["size"] < MAX_BYTES, f"archive size {entry['size']}")
    return entry["size"]


def extract(blob):
    checksum = hashlib.md5(blob, usedforsecurity=False).hexdigest()
    require(checksum == MD5, f"archive MD5 {checksum} differs from {MD5}")
    with ZipFile(BytesIO(blob)) as archive:
        members = [m for m in archive.infolist() if m.filename.endswith(".tsf")]
        require(len(members) == 1, "expected exactly one TSF file")
        lines = archive.read(members[0]).decode("cp1252").splitlines()
    attributes, data = [], {}
    frequency = None
    reading = False
    for line in lines:
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if not reading:
            if line.startswith("@attribute "):
                attributes.append(line.split()[1])
            elif line.startswith("@frequency "):
                frequency = line.split()[1]
            elif line == "@data":
                require(frequency == "monthly", f"frequency {frequency}")
                require(attributes.count("series_name") == 1, f"attributes {attributes}")
                index = attributes.index("series_name")
                reading = True
            continue
        fields = line.split(":")
        require(len(fields) == len(attributes) + 1, "unexpected TSF field count")
        name, values = fields[index], fields[-1].split(",")
        require(name.isascii() and name.isprintable() and name and " " not in name
                and "," not in name and name not in data, f"invalid or duplicate name {name!r}")
        data[name] = values
    eligible = sorted(name for name, values in data.items() if len(values) >= 120)
    require(len(eligible) >= 50, f"only {len(eligible)} eligible series")
    output = StringIO(newline="")
    writer = csv.writer(output, lineterminator="\n")
    writer.writerow(["series_name", "month_index", "value", "is_test"])
    for name in eligible[:50]:
        values = data[name]
        for month, value in enumerate(values, 1):
            require(re.fullmatch(r"[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?", value)
                    and math.isfinite(float(value)), f"invalid {name} month {month}")
            writer.writerow([name, month, value, int(month > len(values) - 24)])
    print("Archive MD5", checksum, "series", len(data), "eligible", len(eligible))
    return output.getvalue().encode("ascii")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--download", action="store_true", help="contact Zenodo")
    source.add_argument("--archive", type=Path, help="reuse a verified local ZIP offline")
    parser.add_argument("--output", type=Path, default=CSV)
    args = parser.parse_args()
    if args.download:
        size = verify_record(json.loads(read_url(RECORD, 1024 * 1024)))
        blob = read_url(f"{RECORD}/files/{ARCHIVE}/content", MAX_BYTES)
        require(len(blob) == size, f"downloaded {len(blob)} bytes, expected {size}")
    else:
        blob = args.archive.read_bytes()
    content = extract(blob)
    args.output.write_bytes(content)
    print("CSV SHA256", hashlib.sha256(content).hexdigest())


if __name__ == "__main__":
    main()
