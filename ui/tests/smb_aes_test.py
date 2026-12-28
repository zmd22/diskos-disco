#!/usr/bin/env python3
"""AES-128-CCM of SMB downloads: a published example, and 400 messages whose results were the same with libsmb2's own code.
With the Disc's compiler and qemu here, also as the Disc runs it, on the vector unit."""
from pathlib import Path
import shutil
import subprocess
import tempfile

UI = Path(__file__).resolve().parents[1]
LIB = UI / "vendor/libsmb2/lib"
CROSS = Path("/opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl-gcc")
CODE = r'''
#include "aes128ccm.c"
#include <stdio.h>
static unsigned seed = 1;
static unsigned char next(void) { seed = seed*1103515245+12345; return seed>>16; }
static unsigned long long digest = 1469598103934665603ull;
static void add(const unsigned char *p, size_t n) { while (n--) digest = (digest^*p++)*1099511628211ull; }
int main(void) {
    /* NIST SP 800-38C, example 1 */
    unsigned char key[16], nonce[13], more[40], mac[16], again[16], text[4] = {0x20, 0x21, 0x22, 0x23};
    for (int i = 0; i < 16; i++) key[i] = 0x40+i;
    for (int i = 0; i < 13; i++) nonce[i] = 0x10+i;
    for (int i = 0; i < 40; i++) more[i] = i;
    aes128ccm_encrypt(key, nonce, 7, more, 8, text, 4, mac, 4);
    if (memcmp(text, "\x71\x62\x01\x5b", 4) || memcmp(mac, "\x4d\xac\x25\x5d", 4)) return puts("wrong result for the NIST example"), 1;
    static unsigned char p[70000], plain[70000];
    for (int t = 0; t < 400; t++) {
        for (int i = 0; i < 16; i++) key[i] = next();
        for (int i = 0; i < 13; i++) nonce[i] = next();
        for (int i = 0; i < 40; i++) more[i] = next();
        size_t len = t, off = t%7, nlen = t%3 ? 11 : 7+t%7, alen = t%41;
        if (t >= 300) { len += next()*256; len += next(); }
        for (size_t i = 0; i < len; i++) p[off+i] = plain[i] = next();
        aes128ccm_encrypt(key, nonce, nlen, more, alen, p+off, len, mac, 16);
        add(p+off, len);
        add(mac, 16);
        if (aes128ccm_decrypt(key, nonce, nlen, more, alen, p+off, len, mac, 16) || memcmp(p+off, plain, len))
            return printf("message %d doesn't come back\n", t), 1;
        if (!len) continue;
        aes128ccm_encrypt(key, nonce, nlen, more, alen, p+off, len, again, 16);
        p[off+len/2] ^= 1;
        if (!aes128ccm_decrypt(key, nonce, nlen, more, alen, p+off, len, mac, 16)) return printf("changed message %d accepted\n", t), 1;
    }
    int vector = 0;
#ifdef CCM_HAVE_MSA
    struct ccm_aes aes;
    ccm_set_key(&aes, key);
    vector = ccm_msa_works(&aes);
#endif
    printf("%016llx vector=%d\n", digest, vector);
    return 0;
}
'''

with tempfile.TemporaryDirectory() as d:
    d = Path(d)
    (d / "t.c").write_text(CODE)
    # name, compiler, how it is started, whether the vector unit has to be used
    ways = [("tables", ["cc", "-g", "-fsanitize=address,undefined"], [], 0)]
    qemu = shutil.which("qemu-mipsel-static")
    if CROSS.exists() and qemu:
        ways.append(("vector unit", [str(CROSS), "-static", "-mmsa"], [qemu, "-cpu", "P5600"], 1))
    for name, cc, start, vector in ways:
        subprocess.run([*cc, "-O2", "-D_GNU_SOURCE", "-DHAVE_STDINT_H", "-DHAVE_STRING_H", "-DHAVE_SYS_TYPES_H", f"-I{LIB}",
                        f"-I{UI}/vendor/libsmb2/include", f"-I{UI}/vendor/libsmb2/include/smb2",
                        str(d / "t.c"), str(LIB / "aes128ccm-msa.c"), "-o", str(d / "t")], check=True)
        r = subprocess.run([*start, str(d / "t")], capture_output=True, text=True, timeout=60)
        assert not r.returncode and r.stdout == f"9f83bfcd9f463dfc vector={vector}\n", (name, r.returncode, r.stdout, r.stderr)
        print("PASS", name)
