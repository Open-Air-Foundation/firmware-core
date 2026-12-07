#!/usr/bin/env python3
"""Read or provision the OneOpenAir board ID using the ESP-IDF Python environment."""

import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile


EFUSE_TABLE = (
    Path(__file__).resolve().parents[1]
    / "products/oneopenair/main/efuse/esp_efuse_custom_table.csv"
)
BOARD_FIELD = "USER_DATA_OOA_BOARD_ID"
USER_BLOCK = "BLOCK_USR_DATA"
GEN10_ID = 0xA6
BOARD_NAMES = {
    0x00: "Unprovisioned (unsupported)",
    GEN10_ID: "ONE Gen 10",
    0xA5: "ONE Gen 9 (unsupported on ESP32-C5)",
    0x5A: "Open Air (unsupported on ESP32-C5)",
}


def read_summary(command):
    with tempfile.TemporaryDirectory(prefix="oneopenair-board-") as directory:
        output = Path(directory) / "summary.json"
        subprocess.run(
            command + ["summary", "--format", "json", "--file", str(output), BOARD_FIELD, USER_BLOCK],
            check=True, stdout=subprocess.PIPE, text=True,
        )
        summary = json.loads(output.read_text())
    board = summary[BOARD_FIELD]
    block = summary[USER_BLOCK]
    if not board["readable"] or not block["readable"]:
        raise RuntimeError("Cannot read the board ID and user-data block")
    return board, block


def print_board(board_id):
    name = BOARD_NAMES.get(board_id, "Unknown (unsupported)")
    print(f"OneOpenAir board: {name}; eFuse ID: 0x{board_id:02X}", flush=True)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="Programming an ESP32-C5 user-data block is permanent.",
    )
    transport = parser.add_mutually_exclusive_group(required=True)
    transport.add_argument("--port", "-p", help="ESP32-C5 serial port")
    transport.add_argument("--virtual-file", type=Path, help="Simulate eFuses in this file")
    actions = parser.add_subparsers(dest="action", required=True)
    actions.add_parser("check", help="Read the ID and show the firmware's board selection")
    setter = actions.add_parser("set", help="Program a blank user-data block")
    setter.add_argument("board", choices=["gen10"])
    args = parser.parse_args()

    command = [sys.executable, "-m", "espefuse", "--chip", "esp32c5"]
    if args.virtual_file is not None:
        command += ["--virt", "--path-efuse-file", str(args.virtual_file)]
    else:
        command += ["--port", args.port]
    command += ["--extend-efuse-table", str(EFUSE_TABLE)]

    board, block = read_summary(command)
    print_board(board["value"])
    if args.action == "check":
        return
    if board["value"] == GEN10_ID:
        print("Already set; no eFuses changed.")
        return
    # RS coding covers the entire user block, including the custom MAC.
    if any(bytes.fromhex(block["value"])):
        raise RuntimeError("User-data block is already programmed; cannot set the board ID")
    if not board["writeable"] or not block["writeable"]:
        raise RuntimeError("User-data block is write-protected")

    # espefuse prompts for BURN before writing.
    subprocess.run(command + ["burn_efuse", BOARD_FIELD, hex(GEN10_ID)], check=True)
    board, _ = read_summary(command)
    if board["value"] != GEN10_ID:
        raise RuntimeError("Board ID readback does not match ONE Gen 10")
    print_board(board["value"])


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        if error.stdout:
            print(error.stdout, file=sys.stderr, end="")
        sys.exit(error.returncode)
    except (OSError, ValueError, KeyError, RuntimeError) as error:
        sys.exit(f"Error: {error}")
