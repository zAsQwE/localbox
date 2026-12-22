#!/usr/bin/env python3
"""Prepare the game's public CA bundle, optionally installing the CA after consent."""
import argparse
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "launcher"))
from setup import runtime

def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--file-only", action="store_true", help="Prepare files without importing a system CA")
    parser.add_argument("--server-url", default="auto")
    args = parser.parse_args(argv)
    runtime.activate()
    from setup import certs, game_trust, game_tls, platform as plat, settings
    address = plat.local_ip() if args.server_url == "auto" else game_tls.server_address(args.server_url)
    options = settings.load()
    options["game_trust"] = not args.file_only
    settings.save(options)
    if not certs.ensure_cert(address.partition(":")[0], extra_names=["localhost", plat.local_ip()]):
        return 1
    if not args.file_only and not game_trust.heal(confirmed=True):
        # A denied/failed import must not become an automatic prompt on every start.
        options = settings.load()
        options["game_trust"] = False
        settings.save(options)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
