#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Stone's text faces: Nunito Bold (OFL-1.1), cut from the variable font by tools/gen_theme_fonts.py's converter.

Usage: python3 themes/stone/gen_fonts.py [--src DIR] [--converter lv_font_conv.js]
"""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent.parent / 'tools'))
import gen_theme_fonts as tool  # noqa: E402

if __name__ == '__main__':
    a = tool.arguments().parse_args()
    faces = [('ui', 'concepts/Nunito-VF.ttf', {'wght': 700}, (12, 14, 16, 18, 20, 24), tool.TEXT)]
    print('\n'.join(tool.make('stone', faces, HERE, a.src, a.converter)))
