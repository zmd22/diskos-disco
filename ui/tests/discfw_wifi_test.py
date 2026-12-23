#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Wi-Fi on discfw: wifi.c's commands straight to the supplicant's socket, against fake_wpa.py, without starting a process."""
import os, pathlib, re, subprocess, sys, tempfile, time

UI = pathlib.Path(__file__).resolve().parent.parent
src = (UI / "wifi.c").read_text()


def func(name):
    m = re.search(r"^static [^\n;]*\b%s\([^;{]*\) \{\n.*?^\}\n" % name, src, re.M | re.S)
    assert m, name
    return m[0]


names = ["wcli", "wcli_all", "wifi_ssid_decode", "wifi_ssid_field_eq", "wifi_status", "wifi_radio_on", "wpa_ready",
         "wifi_sanitize_savenets", "wpa_q", "wpa_hex", "wifi_reply_ok", "wifi_step", "wifi_apply_net", "wifi_remove_ssid"]
HARNESS = r'''
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#define ON_DISCFW 1
%s
#define CHECK(c) do { if (!(c)) { printf("FAILED: %%s\n", #c); bad = 1; } else printf("ok: %%s\n", #c); } while (0)
int main(int argc, char **argv) {
    int bad = 0;
    char ss[64], ip[32];
    if (argc > 1 && !strcmp(argv[1], "none")) {
        CHECK(!wifi_radio_on());
        CHECK(!wpa_ready());
        CHECK(!wifi_status(ss, sizeof ss, ip, sizeof ip));
        CHECK(wcli_all("scan_results", 1 << 20) == NULL);
        return bad;
    }
    if (argc > 1) {
        CHECK(wifi_radio_on());
        CHECK(!wpa_ready());
        return bad;
    }
    CHECK(wifi_radio_on());
    CHECK(wpa_ready());
    CHECK(wifi_status(ss, sizeof ss, ip, sizeof ip) && !strcmp(ss, "Home") && !strcmp(ip, "192.168.0.77"));
    CHECK(wifi_sanitize_savenets());
    char *all = wcli_all("scan_results", 1 << 20);
    CHECK(all && strstr(all, "[ESS]\tCaf\\xc3\\xa9\n"));
    free(all);
    char id[32];
    CHECK(wcli("add_network", id, sizeof id) && atoi(id) == 1);
    CHECK(!wifi_apply_net(1, "Caf\xc3\xa9", "it's \"a\" \\ pass word"));
    CHECK(wifi_status(ss, sizeof ss, ip, sizeof ip) && !strcmp(ss, "Caf\xc3\xa9"));
    CHECK(!strcmp(wifi_apply_net(7, "x", NULL), "Couldn't configure Wi-Fi"));
    CHECK(wifi_remove_ssid("Caf\xc3\xa9"));
    CHECK(!wifi_remove_ssid("Caf\xc3\xa9"));
    CHECK(access(WPA_ME, F_OK) != 0);
    return bad;
}
''' % "\n".join(func(n) for n in names)

rc = 0
with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    sock, log = d / "wpa/wlan0", d / "log"
    (d / "t.c").write_text(HARNESS)
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-DDISKOS_DISCFW", '-DWPA_SOCK="%s"' % sock, '-DWPA_ME="%s"' % (d / "me"),
                    "-o", d / "t", d / "t.c"], check=True)
    rc |= subprocess.run([d / "t", "none"]).returncode
    for mode in ("", "slow"):
        fake = subprocess.Popen([sys.executable, UI / "tests/fake_wpa.py", sock, log], env=dict(os.environ, FAKE_WPA=mode))
        try:
            while not sock.exists():
                time.sleep(0.02)
            rc |= subprocess.run([d / "t"] + ([mode] if mode else [])).returncode
        finally:
            fake.kill()
            fake.wait()
            sock.unlink()
    want = 'SET_NETWORK 1 psk "it\'s "a" \\ pass word"\n'
    print("ok: the password arrives as typed" if want in log.read_text() else "FAILED: the password arrives as typed")
    rc |= want not in log.read_text()
sys.exit(rc)
