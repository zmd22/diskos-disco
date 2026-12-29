#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Braun's large track title: Inter SemiBold (OFL-1.1); its other faces are shared ones, cut from the variable font by tools/gen_theme_fonts.py's converter.

Usage: python3 themes/braun/gen_fonts.py [--src DIR] [--converter lv_font_conv.js]
"""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / 'tools'))
import gen_theme_fonts as tool  # noqa: E402

if __name__ == '__main__':
    a = tool.arguments().parse_args()
    faces = [('ui', 'concepts/Inter-VF.ttf', {'wght': 600}, (24,), tool.TEXT)]
    print('\n'.join(tool.make('braun', faces, HERE, a.src, a.converter)))
