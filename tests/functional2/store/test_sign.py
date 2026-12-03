import json
import sys
from pathlib import Path

import pytest

from testlib.fixtures.file_helper import with_files
from testlib.fixtures.command import CommandResult
from testlib.fixtures.nix import Nix, with_diverted_store
from testlib.utils import get_global_asset

# Content-addressed paths do not need signatures, so a client may ask for any
# number of them and still satisfy the policy.
MAX_SIGS = 1000


@pytest.fixture(autouse=True)
def nix_command(nix: Nix):
    nix.settings.add_xp_feature("nix-command")


def mkdrv(name: str = "foo") -> str:
    return f"""
    with import ./config.nix; mkDerivation {{
        name = "{name}";
        builder = builtins.toFile "builder" "mkdir $out; echo hello > $out/foo";
    }}
"""


def make_key(nix: Nix, directory: Path, name: str) -> tuple[Path, str]:
    sk = directory / f"sk-{name}"
    pk = directory / f"pk-{name}"
    nix.nix_store(["--generate-binary-cache-key", name, sk, pk]).run().ok()
    return sk, pk.read_text().strip()


def build(nix: Nix, *args: str, name: str = "foo") -> str:
    return (
        nix.nix_build(["-E", mkdrv(name), "--no-out-link", *args]).run().ok().stdout_plain.strip()
    )


def info(nix: Nix, path: str, *args: str) -> dict:
    data = json.loads(nix.nix(["path-info", "--json", *args, path]).run().ok().stdout_plain)
    return {entry["path"]: entry for entry in data}[path]


def signers(entry: dict) -> set[str]:
    return {sig.split(":", 1)[0] for sig in entry.get("signatures", [])}


def verify(nix: Nix, out: str, *args: str) -> CommandResult:
    return nix.nix(["store", "verify", "-r", out, *args]).run()


@with_files({"config.nix": get_global_asset("config.nix")})
def test_sign(nix: Nix, tmp_path: Path):
    sk, pk = make_key(nix, tmp_path, "cache.example.org")

    out = build(nix)
    assert "cache.example.org" not in signers(info(nix, out))

    nix.nix(["store", "sign", "--key-file", str(sk), out]).run().ok()
    assert signers(info(nix, out)) == {"cache.example.org"}

    verify(nix, out, "--sigs-needed", "1", "--trusted-public-keys", pk).ok()


@with_files({"config.nix": get_global_asset("config.nix")})
@pytest.mark.no_daemon
def test_sign_multiple_keys(nix: Nix, tmp_path: Path):
    sk1, pk1 = make_key(nix, tmp_path, "cache1.example.org")
    sk2, pk2 = make_key(nix, tmp_path, "cache2.example.org")

    out = build(nix, "--secret-key-files", f"{sk1} {sk2}")

    signed = info(nix, out)
    assert signed["ultimate"] is True
    assert signers(signed) == {"cache1.example.org", "cache2.example.org"}

    verify(nix, out).ok()
    verify(nix, out, "--sigs-needed", "1").expect(2)
    verify(nix, out, "--sigs-needed", "1", "--trusted-public-keys", pk1).ok()
    verify(nix, out, "--sigs-needed", "2", "--trusted-public-keys", pk1).expect(2)
    verify(nix, out, "--sigs-needed", "2", "--trusted-public-keys", f"{pk1} {pk2}").ok()
    nix.nix(
        ["store", "verify", "--all", "--sigs-needed", "2", "--trusted-public-keys", pk1]
    ).run().expect(2)
    nix.nix(
        ["store", "verify", "--all", "--sigs-needed", "2", "--trusted-public-keys", f"{pk1} {pk2}"]
    ).run().ok()


@with_files({"config.nix": get_global_asset("config.nix")})
def test_sign_accumulates_signatures(nix: Nix, tmp_path: Path):
    sk1, pk1 = make_key(nix, tmp_path, "cache1.example.org")
    sk2, pk2 = make_key(nix, tmp_path, "cache2.example.org")

    out = build(nix)

    nix.nix(["store", "sign", "--key-file", str(sk1), out]).run().ok()
    nix.nix(["store", "sign", "--key-file", str(sk2), out]).run().ok()

    assert signers(info(nix, out)) == {"cache1.example.org", "cache2.example.org"}

    verify(nix, out).ok()
    verify(nix, out, "--sigs-needed", "1", "--trusted-public-keys", pk1).ok()
    verify(nix, out, "--sigs-needed", "2", "--trusted-public-keys", pk1).expect(2)
    verify(nix, out, "--sigs-needed", "2", "--trusted-public-keys", f"{pk1} {pk2}").ok()


@with_files({"config.nix": get_global_asset("config.nix")})
def test_sign_unsigned(nix: Nix, tmp_path: Path):
    sk1, pk1 = make_key(nix, tmp_path, "cache1.example.org")

    out = build(nix)

    unsigned = info(nix, out)
    assert unsigned["ultimate"] is True
    assert "signatures" not in unsigned

    verify(nix, out).ok()
    verify(nix, out, "--sigs-needed", "1").expect(2)
    verify(nix, out, "--sigs-needed", "1", "--trusted-public-keys", pk1).expect(2)

    nix.nix(["store", "sign", "--key-file", str(sk1), out]).run().ok()
    verify(nix, out, "--sigs-needed", "1", "--trusted-public-keys", pk1).ok()


@with_files({"config.nix": get_global_asset("config.nix")})
def test_sign_content_addressed(nix: Nix, tmp_path: Path):
    sk, pk = make_key(nix, tmp_path, "cache1.example.org")

    source = tmp_path / "source"
    source.write_text("hello\n")

    out = nix.nix(["store", "add-file", str(source)]).run().ok().stdout_plain.strip()
    ca = info(nix, out)["ca"]
    assert isinstance(ca, str)
    assert ca.startswith("fixed:sha256:")

    # Content addressed contents is considered as signed with the maximum
    # amount of signatures requested. It is NOT signed though.
    verify(nix, out).ok()
    verify(nix, out, "--sigs-needed", str(MAX_SIGS)).ok()

    # Signing a content-addressed path must not overflow its valid signatures.
    nix.nix(["store", "sign", "--key-file", str(sk), out]).run().ok()
    verify(nix, out, "--sigs-needed", str(MAX_SIGS), "--trusted-public-keys", pk).ok()


@with_files({"config.nix": get_global_asset("config.nix")})
def test_sign_cache_roundtrip(nix: Nix, tmp_path: Path):
    sk1, pk1 = make_key(nix, tmp_path, "cache1.example.org")
    sk2, pk2 = make_key(nix, tmp_path, "cache2.example.org")

    out = build(nix)
    nix.nix(["store", "sign", "--key-file", str(sk1), out]).run().ok()

    cache = tmp_path / "cache"
    nix.nix(["copy", "--to", f"file://{cache}", out]).run().ok()

    cached = info(nix, out, "--store", f"file://{cache}")
    assert signers(cached) == {"cache1.example.org"}
    assert cached.get("ultimate", False) is False

    nix.nix(["store", "sign", "--store", f"file://{cache}", "--key-file", str(sk2), out]).run().ok()

    accumulated = info(nix, out, "--store", f"file://{cache}")
    assert signers(accumulated) == {"cache1.example.org", "cache2.example.org"}

    nix.nix(
        [
            "store",
            "verify",
            "--store",
            f"file://{cache}",
            "--sigs-needed",
            "2",
            "--trusted-public-keys",
            f"{pk1} {pk2}",
            out,
        ]
    ).run().ok()


@with_files({"config.nix": get_global_asset("config.nix")})
@with_diverted_store
@pytest.mark.no_daemon
@pytest.mark.skipif(sys.platform == "darwin", reason="diverted stores cannot build on Darwin")
def test_sign_diverted_store(nix: Nix, tmp_path: Path):
    sk1, pk1 = make_key(nix, tmp_path, "cache1.example.org")
    sk2, pk2 = make_key(nix, tmp_path, "cache2.example.org")

    at_build = build(nix, "--secret-key-files", f"{sk1} {sk2}")
    after_build = build(nix, name="signed-after")
    for sk in (sk1, sk2):
        nix.nix(["store", "sign", "--key-file", str(sk), after_build]).run().ok()

    expected = {"cache1.example.org", "cache2.example.org"}
    assert signers(info(nix, at_build)) == expected
    assert signers(info(nix, after_build)) == expected

    out = at_build
    other = tmp_path / "store0"
    nix.nix(["copy", "--to", str(other), out]).run().expect(1)
    nix.nix(["copy", "--to", str(other), "--trusted-public-keys", pk1, out]).run().ok()

    nix.nix(["store", "verify", "--store", str(other), "-r", out]).run().expect(2)
    nix.nix(
        ["store", "verify", "--store", str(other), "-r", out, "--trusted-public-keys", pk1]
    ).run().ok()
    nix.nix(
        [
            "store",
            "verify",
            "--store",
            str(other),
            "-r",
            out,
            "--sigs-needed",
            "2",
            "--trusted-public-keys",
            f"{pk1} {pk2}",
        ]
    ).run().ok()


@with_files({"config.nix": get_global_asset("config.nix")})
@with_diverted_store
@pytest.mark.no_daemon
@pytest.mark.skipif(sys.platform == "darwin", reason="diverted stores cannot build on Darwin")
def test_sign_copy_does_not_strip_signatures(nix: Nix, tmp_path: Path):
    sk, pk = make_key(nix, tmp_path, "cache1.example.org")
    other = tmp_path / "store0"

    signed = build(nix)
    nix.nix(["store", "sign", "--key-file", str(sk), signed]).run().ok()

    nix.nix(["copy", "--to", str(other), signed]).run().expect(1)
    nix.nix(["copy", "--to", f"{other}?require-sigs=false", signed]).run().ok()
    nix.nix(
        ["store", "verify", "--store", str(other), "-r", signed, "--trusted-public-keys", pk]
    ).run().ok()


@with_diverted_store
@pytest.mark.no_daemon
@pytest.mark.skipif(sys.platform == "darwin", reason="diverted stores cannot build on Darwin")
def test_ca_path_copies_without_signatures(nix: Nix, tmp_path: Path):
    other = tmp_path / "store0"

    source = tmp_path / "source"
    source.write_text("hello\n")

    ca = nix.nix(["store", "add-file", str(source)]).run().ok().stdout_plain.strip()
    assert "signatures" not in info(nix, ca)

    nix.nix(["copy", "--to", str(other), ca]).run().ok()
    nix.nix(["store", "verify", "--store", str(other), "-r", ca]).run().ok()
