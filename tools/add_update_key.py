# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Add a fork's own update key to platform/update_key.hpp, next to the keys already trusted.

A fork's programs then install, from a USB stick, both the project's archives and the fork's own, signed by
tools/package_release.py. Only the public key is read and written here; the private one stays on its owner's PC, under
.secrets/ (never in git). docs/MAINTENANCE.md says how to make the pair.

Usage: add_update_key.py <public key, PEM>
"""

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import package_release  # noqa: E402

HEADER = ROOT / "platform/update_key.hpp"
MIN_BITS = 3072


def public_der(path: Path) -> bytes:
    """The key as DER SubjectPublicKeyInfo; refused unless it is an RSA public key of 3072 bits or more."""
    if b"PRIVATE KEY" in path.read_bytes():
        raise SystemExit("FAIL: this is a private key: keep it to yourself, and give its public key (-pubout)")
    modulus = subprocess.run(
        ["openssl", "rsa", "-pubin", "-in", str(path), "-noout", "-modulus"], capture_output=True, text=True
    )
    found = re.fullmatch(r"Modulus=([0-9A-F]+)", modulus.stdout.strip())
    if modulus.returncode or not found:
        raise SystemExit("FAIL: not an RSA public key in PEM")
    if int(found.group(1), 16).bit_length() < MIN_BITS:
        raise SystemExit(f"FAIL: the key has less than {MIN_BITS} bits")
    convert = ["openssl", "pkey", "-pubin", "-in", str(path), "-outform", "DER"]
    return subprocess.run(convert, capture_output=True, check=True).stdout


def add(header: Path, path: Path) -> str:
    """Adds the key to that header, after the others. Returns its name there."""
    der = public_der(path)
    keys = package_release.project_keys(header)
    if der in keys:
        raise SystemExit("FAIL: this key is already trusted")
    name = f"kUpdateKey{len(keys) + 1}"
    rows = [", ".join(f"0x{byte:02x}" for byte in der[i : i + 19]) for i in range(0, len(der), 19)]
    array = f"const unsigned char {name}[] = {{\n" + "".join(f"    {row},\n" for row in rows) + "};\n\n"
    push = f"    keys.push_back(std::string(reinterpret_cast<const char*>({name}), sizeof({name})));\n"
    text = header.read_text()
    for anchor, added in (("inline std::vector<std::string> trustedUpdateKeys()", array), ("    return keys;\n", push)):
        if text.count(anchor) != 1:
            raise SystemExit(f"FAIL: {header.name} is not laid out as expected")
        text = text.replace(anchor, added + anchor)
    header.write_text(text)
    return name


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    print(f"added to {HEADER.relative_to(ROOT)} as {add(HEADER, Path(sys.argv[1]))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
