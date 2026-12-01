#!/usr/bin/env python3
"""Instrument derived PSP shards for an exclusive, scene-scoped menu budget."""

import argparse
import re
from pathlib import Path


SCOPES = {
    "8051BC78": 0,  # Scene draw
    "805C2948": 1,  # Control group
    "8063DB84": 2,  # Layout UI control
    "805E91A8": 3,  # MainLayout pre-draw
    "805E91BC": 4,  # MainLayout preparation
    "805E9268": 5,  # MainLayout draw
    "805E805C": 6,  # Text
    "805E7F38": 7,  # Picture
    "80078EF0": 8,  # Pane calculation
    "80564D60": 9,  # Scene dispatch
    "8059F508": 10,  # Menu renderer
    "80622764": 11,  # Section draw
    "805CEE08": 12,  # Text writer
    "805CF2BC": 13,  # Text writer child
    "805CF598": 14,  # Text writer child
    "805CF680": 15,  # Text writer child
}


def instrument(text):
    for address, kind in SCOPES.items():
        marker = f'#line 1 "func_{address}.cpp"\n'
        if marker not in text:
            continue
        before, body = text.split(marker)
        pattern = r'(void func_' + address + r'\(CpuContext\* MKW_RESTRICT ctx\)\n\{)'
        body, count = re.subn(
            pattern, rf'\1\n    PspMenuControlScope scope({kind}, ctx->gpr[3]);', body
        )
        if count != 1:
            raise ValueError(f"unexpected function body at {address}")
        text = before + marker + body
    return ('#include "guest_abi/guest_abi.h"\n'
            '#include "psp_menu_control_profile.h"\n' + text)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_text(instrument(args.source.read_text()))
