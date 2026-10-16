#!/usr/bin/env python3
"""Redact the build's baked credentials from its log_dictionary.json.

The dictionary generator copies the image's whole read-only string pool so that %s arguments
resolve, so a build's token, claim key or PSK secret lands in the file as plain text. Decoding is
keyed by address, so replacing those strings leaves every log line decodable.

The values are read from the build's own .config, beside the dictionary, and never printed.

Usage: sanitize_log_dictionary.py <build>/<sample>/zephyr/log_dictionary.json [-o OUT]
"""

import argparse
import json
import re
import sys
from pathlib import Path

REDACTED = "<redacted device credential>"
SECRETS = (
    "PIGEON_TOKEN",
    "PIGEON_NIDD_CLAIM_KEY",
    "PIGEON_COAP_TLS_PSK_SECRET",
    "PIGEON_MQTT_TLS_PSK_SECRET",
)


def fail(message):
    sys.exit("sanitize_log_dictionary: " + message)


def read_secrets(config):
    """Each non-empty secret in a Kconfig .config, by symbol name."""
    found = {}
    for line in config.read_text(encoding="utf-8").splitlines():
        for name in SECRETS:
            match = re.fullmatch("CONFIG_" + name + r'="(.*)"', line)
            if match and match.group(1):
                found[name] = re.sub(r"\\(.)", r"\1", match.group(1))
    return found


def main():
    parser = argparse.ArgumentParser(description="Redact device credentials from a log dictionary.")
    parser.add_argument("dictionary", type=Path, help="the build's log_dictionary.json")
    parser.add_argument("-o", "--output", type=Path,
                        help="default: log_dictionary.sanitized.json beside the input")
    args = parser.parse_args()

    config = args.dictionary.parent / ".config"
    if not config.is_file():
        fail("no .config beside " + str(args.dictionary) + "; pass the build's own dictionary")
    secrets = read_secrets(config)

    database = json.loads(args.dictionary.read_text(encoding="utf-8"))
    mappings = database.get("string_mappings")
    if not isinstance(mappings, dict):
        fail("no string_mappings object in " + str(args.dictionary))

    counts = dict.fromkeys(secrets, 0)
    for address, text in mappings.items():
        hits = [name for name, value in secrets.items() if value in text]
        if hits:
            mappings[address] = REDACTED
            for name in hits:
                counts[name] += 1

    out = json.dumps(database, indent=4)
    if any(value in out for value in secrets.values()):
        fail("a credential survives outside string_mappings; nothing written")

    output = args.output or args.dictionary.with_name("log_dictionary.sanitized.json")
    output.write_text(out, encoding="utf-8")
    for name, count in counts.items():
        print(name + ": " + str(count) + " string(s) redacted")
    print("wrote " + str(output))


if __name__ == "__main__":
    main()
