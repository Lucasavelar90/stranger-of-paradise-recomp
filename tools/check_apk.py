"""Reject private inputs and unexpected entries in a public build."""
import sys
from zipfile import ZipFile

ALLOWED = {"classes.dex", "AndroidManifest.xml", "resources.arsc",
           "res/drawable/mark.xml", "lib/arm64-v8a/libplayer.so"}

def check(path):
    with ZipFile(path) as z:
        names = z.namelist()
        contents = {s for s in names if not s.startswith("META-INF/")}
        if contents != ALLOWED or len(names) != len(set(names)) or z.testzip():
            raise ValueError(f"Unexpected package contents: {contents ^ ALLOWED}")
        for name in set(names) - ALLOWED:
            if name not in {"META-INF/MANIFEST.MF", "META-INF/SOPLAB.SF", "META-INF/SOPLAB.RSA"}:
                raise ValueError(name)
        data = z.read("lib/arm64-v8a/libplayer.so")
        if data[:5] != b"\x7fELF\x02" or data[18:20] != b"\xb7\x00":
            raise ValueError("Expected ARM64 ELF")
        print("Public package contents verified.")

if __name__ == "__main__":
    check(sys.argv[1])
