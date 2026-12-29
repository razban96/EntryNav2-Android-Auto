# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A fork's own update key added by tools/add_update_key.py, on a copy of platform/update_key.hpp.

The compiled header then trusts the project's key and the new one, in that order; the packager signs with the new key
and still refuses a third. A private key, a short one, another kind and one already there are refused, and the header
stays as it was.
"""

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import add_update_key  # noqa: E402
import package_release  # noqa: E402

PRINT_KEYS = """#include <stdio.h>
#include "update_key.hpp"
int main() {
    const std::vector<std::string> keys = evo::trustedUpdateKeys();
    for (size_t i = 0; i < keys.size(); ++i, puts(""))
        for (size_t j = 0; j < keys[i].size(); ++j) printf("%02x", static_cast<unsigned char>(keys[i][j]));
}
"""


def openssl(*args) -> bytes:
    return subprocess.run(["openssl", *map(str, args)], check=True, capture_output=True).stdout


def make_key(work: Path, name: str, *kind: str) -> tuple:
    """A new private key and its public one, both PEM."""
    private, public = work / f"{name}.pem", work / f"{name}.pub.pem"
    openssl("genpkey", *kind, "-out", private)
    openssl("pkey", "-in", private, "-pubout", "-out", public)
    return private, public


def compiled_keys(work: Path) -> list:
    source, program = work / "keys.cpp", work / "keys"
    source.write_text(PRINT_KEYS)
    subprocess.run(["g++", "-std=c++11", "-Wall", "-Werror", f"-I{work}", source, "-o", program], check=True)
    return [bytes.fromhex(line) for line in subprocess.check_output([program], text=True).split()]


def refused(header: Path, key: Path, reason: str) -> None:
    before = header.read_bytes()
    try:
        add_update_key.add(header, key)
    except SystemExit as refusal:
        assert reason in str(refusal), refusal
    else:
        raise AssertionError(f"{key.name} was added")
    assert header.read_bytes() == before


def main() -> int:
    rsa = ("-algorithm", "RSA", "-pkeyopt")
    project = package_release.project_keys()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        header = work / "update_key.hpp"
        header.write_bytes((ROOT / "platform/update_key.hpp").read_bytes())
        private, public = make_key(work, "fork", *rsa, "rsa_keygen_bits:3072")
        third, _ = make_key(work, "third", *rsa, "rsa_keygen_bits:3072")
        _, short = make_key(work, "short", *rsa, "rsa_keygen_bits:2048")
        _, curve = make_key(work, "curve", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256")

        refused(header, private, "private key")
        refused(header, short, "3072")
        refused(header, curve, "RSA")
        add_update_key.add(header, public)
        refused(header, public, "already")

        fork = openssl("pkey", "-pubin", "-in", public, "-outform", "DER")
        assert compiled_keys(work) == [*project, fork], "the project's key first, then the fork's"
        trusted = package_release.project_keys(header)
        assert trusted == [*project, fork], "the packager reads the same keys"
        assert package_release.sign(b"list", private, trusted)
        try:
            package_release.sign(b"list", third, trusted)
        except SystemExit as refusal:
            assert "not one the programs trust" in str(refusal)
        else:
            raise AssertionError("a third key signed a release")
    print("PASS update key: a fork's key trusted beside the project's; private, short, other or known keys refused")
    return 0


if __name__ == "__main__":
    sys.exit(main())
