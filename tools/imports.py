"""Generate the private runtime lookup table from a local prepared image and public symbols."""
import argparse
import re
from pathlib import Path

def names(image, aerolib, upstream):
    symbols = dict(re.findall(r'STUB\(\s*"([^"]+)",\s*([A-Za-z_0-9]+)\s*\)', aerolib))
    for nid, symbol in re.findall(r'\{"([^"#]+)[^"]*","([A-Za-z_0-9]+)"\}', upstream):
        symbols.setdefault(nid, symbol)
    ids = set(re.findall(rb'([A-Za-z0-9+-]{11}#(?:[A-Za-z0-9+-]{1,3}#[A-Za-z0-9+-]{1,3}|lib[A-Za-z0-9_]{1,90}))\0', image))
    known = set(re.findall(r'\{"([^"]+)"', upstream))
    for raw in sorted(ids):
        scoped = raw.decode("ascii")
        # These two scopes belong to linked modules in the 1.00 study.
        if scoped.endswith(("#G#H", "#libSceLibcInternal")):
            continue
        symbol = symbols.get(scoped.split("#")[0])
        if symbol and scoped not in known:
            yield '{"%s","%s"},\n' % (scoped, symbol)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("image", "aerolib", "runtime"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    src = args.runtime / "src"
    table = list(names(args.image.read_bytes(), args.aerolib.read_text(encoding="utf-8"),
                       (src / "import_names.inc").read_text(encoding="utf-8")))
    if not table:
        parser.error("No matching scoped imports")
    with (src / "sop_import_names.inc").open("x", encoding="ascii") as out:
        out.writelines(table)
    print(len(table), "names written. Keep this file local.")
