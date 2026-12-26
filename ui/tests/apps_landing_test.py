#!/usr/bin/env python3
"""Every built-in app's landing screen in every theme, dark and light: icon, texts that fit, nothing started.
Build first: make -C ui CROSS= host-render. --out DIR keeps a picture of each."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile
from render_test import save_png

ui = Path(__file__).resolve().parents[1]
exe = ui / "tests/host_build/host-render"
config = ui / "tests/host_build/diskos.conf"
THEMES = {6: "stone", 8: "ring", 9: "braun", 10: "disco", 11: "null", 12: "squash", 13: "zune", 15: "graphite", 16: "dunkel", 17: "tide", 18: "blink", 19: "peek"}
DARK_ONLY = (11, 16, 17, 18, 19)


def render(preset, variant, view, out):
    config.unlink(missing_ok=True)
    return subprocess.run([str(exe), str(preset), str(variant), view, "0", str(out)], capture_output=True, text=True, timeout=40)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    assert exe.is_file(), "Build with make -C ui CROSS= host-render first"
    apps = re.findall(r'#define APP_BUILTIN_\w+ "([^"]+)"', (ui / "screens.h").read_text())
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for preset, name in THEMES.items():
            for variant in (0,) if preset in DARK_ONLY else (0, 1):
                r = render(preset, variant, "apps-check", "/dev/null")
                if r.returncode or "PASS" not in r.stdout:
                    failed += 1
                    print(f"{name} {'light' if variant else 'dark'}: {(r.stdout + r.stderr).strip()[-300:]}")
                if args.out:
                    args.out.mkdir(parents=True, exist_ok=True)
                    for app in apps:
                        ppm = Path(tmp) / "a.ppm"
                        assert render(preset, variant, "app-" + app, ppm).returncode == 0
                        save_png(ppm, args.out / f"{name}-{'light' if variant else 'dark'}-{app.split(':')[1]}.png")
    config.unlink(missing_ok=True)
    assert not failed, f"{failed} theme variants failed"
    print(f"PASS: {len(apps)} built-in apps in {len(THEMES)} themes")


if __name__ == "__main__":
    main()
