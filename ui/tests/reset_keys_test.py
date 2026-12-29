#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reset Disco Settings: every saved setting is either cleared (system.c sys_reset_match) or named below with the reason it
stays. A new setting that is neither makes this fail, so the reset can't fall behind the menus again."""
import glob, os, re, subprocess, sys, tempfile
UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEEP = {                                                   # whole keys, as regular expressions
    "audio and equalizer": r"audio_\w+|eq_\w+|replay_gain|gapless|balance|max_vol|volume|spdif|dac_\w+",
    "the player's own": r"work_mode|artist_class|folder_jump|memory_play|screen_rot|stock_power_save|pwr_hold_ms",
    "time and language": r"auto_time|tz_idx|language",
    "charging and battery": r"charge_\w+|batt_manual",
    "connections and accounts": r"wifi_on|bt_\w+|ma_\w+|mpd_net|lastfm_\w+|ota_allow",
    "what was done, not how it looks": r"search_r\d*|runner_best|songs_seen",
}
keys = set()
for f in glob.glob(UI + "/*.c") + glob.glob(UI + "/*.h") + glob.glob(UI + "/themes/*/*.c"):
    if f.endswith("sqlite3.c"): continue
    t = open(f, errors="replace").read()
    keys |= set(re.findall(r'cfg_(?:get|set)_(?:int|str)(?:_deferred)?\(\s*"(\w+)"', t))
    keys |= set(re.findall(r'\bST_[A-Z]+,\s*"(\w+)"', t))
    keys |= set(re.findall(r'#define \w+_CFG_\w+\s+"(\w+)"', t))
assert len(keys) > 150, len(keys)
# names put together while running (theme prefixes, numbered slots)
MADE = ["dunkel_title_al", "tide_app1", "blink_hint_menu", "peek_mnu", "ring_hint_menu", "rg_app2", "sm_app3", "dk_app1", "nm_app2", "dm_app1", "sc1", "sc12", "apps_p5", "simple_accent_color"]
MADE_KEEP = ["eq_name3", "eq0_t4", "eq1_f2", "search_r2", "bt_codecs_001122334455", "scan", "sco", "theme"]
with tempfile.TemporaryDirectory() as t:
    open(t + "/m.c", "w").write('#include <stdio.h>\nint sys_reset_match(const char *k);\n'
                                'int main(int c, char **v) { for (int i = 1; i < c; i++) printf("%d\\n", sys_reset_match(v[i])); }')
    subprocess.run(["cc", "-w", "-std=gnu11", "-D_GNU_SOURCE", "-DSYSTEM_CORE_ONLY", "-DLV_CONF_INCLUDE_SIMPLE", "-I" + UI,
                    "-I" + UI + "/lvgl", "-ffunction-sections", "-Wl,--gc-sections", UI + "/system.c", t + "/m.c", "-o", t + "/m"], check=True)
    ask = lambda ks: dict(zip(ks, (l == "1" for l in subprocess.check_output([t + "/m", *ks], text=True).split())))
    got = ask(sorted(keys))
    bad = []
    for k, cleared in got.items():
        why = [w for w, r in KEEP.items() if re.fullmatch(r, k)]
        if cleared and why: bad.append(f"{k}: is cleared, but belongs to: {why[0]}")
        if not cleared and not why: bad.append(f"{k}: is neither cleared (system.c RESET_KEYS) nor on the list of what stays")
    bad += [f"{k}: is not cleared" for k, c in ask(MADE).items() if not c]
    bad += [f"{k}: is cleared" for k, c in ask(MADE_KEEP).items() if c]
print("\n".join(bad) or f"reset_keys: {sum(got.values())} settings are cleared, {len(got) - sum(got.values())} stay as listed")
sys.exit(bool(bad))
