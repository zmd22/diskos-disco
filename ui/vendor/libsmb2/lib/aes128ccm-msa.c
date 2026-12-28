/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Disco: AES-128-CCM for the MIPS vector unit (MSA), little endian.
 *
 * The S-box is worked out with 16-entry byte shuffles in a tower field, the method of Mike Hamburg, "Accelerating AES
 * with Vector Permute Instructions" (CHES 2009). A byte is kept as two elements of GF(16), so that one inversion takes
 * five shuffles; an index with its top bit set stands for infinity and gives 0. The tables come from
 * ui/tools/aes_msa_tables.py, for a field of our own; no code was taken from elsewhere.
 * CCM needs two AES blocks for every 16 bytes, one for the data and one for the check. They are worked on side by side.
 *
 * Built with -mmsa, and only called when the kernel reports the vector unit. */
#include "aes128ccm-msa.h"

#ifdef CCM_HAVE_MSA
#include <msa.h>

static const uint8_t inv[16] = {
        0x80, 0x01, 0x09, 0x0e, 0x0d, 0x0b, 0x07, 0x06,
        0x0f, 0x02, 0x0c, 0x05, 0x0a, 0x04, 0x03, 0x08,
};
static const uint8_t inva[16] = {
        0x80, 0x02, 0x01, 0x0f, 0x09, 0x05, 0x0e, 0x0c,
        0x0d, 0x04, 0x0b, 0x0a, 0x07, 0x08, 0x06, 0x03,
};
static const uint8_t in_lo[16] = {
        0x00, 0x01, 0x1c, 0x1d, 0x2d, 0x2c, 0x31, 0x30,
        0x27, 0x26, 0x3b, 0x3a, 0x0a, 0x0b, 0x16, 0x17,
};
static const uint8_t in_hi[16] = {
        0x00, 0x86, 0xfd, 0x7b, 0x8e, 0x08, 0x73, 0xf5,
        0x77, 0xf1, 0x8a, 0x0c, 0xf9, 0x7f, 0x04, 0x82,
};
static const uint8_t s1_u[16] = {
        0x00, 0xc3, 0x4f, 0x0c, 0xfc, 0x7c, 0x43, 0x80,
        0xcf, 0x33, 0x3f, 0x70, 0xbf, 0xb3, 0xf0, 0x8c,
};
static const uint8_t s1_t[16] = {
        0x00, 0xe6, 0x72, 0xb7, 0xe5, 0xc6, 0xc5, 0x23,
        0x51, 0xb4, 0x03, 0x71, 0x20, 0x97, 0x52, 0x94,
};
static const uint8_t s2_u[16] = {
        0x00, 0x7c, 0x20, 0xcf, 0x92, 0x01, 0xef, 0x93,
        0xb3, 0x21, 0xee, 0xce, 0x7d, 0xb2, 0x5d, 0x5c,
};
static const uint8_t s2_t[16] = {
        0x00, 0xd1, 0xe5, 0xf7, 0xe6, 0x25, 0x12, 0xc3,
        0x26, 0xc0, 0x37, 0xd2, 0xf4, 0x03, 0x11, 0x34,
};
static const uint8_t out_u[16] = {
        0x00, 0xcb, 0xd7, 0xb0, 0x21, 0x8d, 0x67, 0xac,
        0x7b, 0x5a, 0xea, 0x3d, 0x46, 0xf6, 0x91, 0x1c,
};
static const uint8_t out_t[16] = {
        0x00, 0x9f, 0x61, 0x16, 0xc2, 0x2a, 0x77, 0xe8,
        0x89, 0x4b, 0x5d, 0x3c, 0xb5, 0xa3, 0xd4, 0xfe,
};
static const uint8_t mix0[16] = {
        0x00, 0x05, 0x0a, 0x0f, 0x04, 0x09, 0x0e, 0x03,
        0x08, 0x0d, 0x02, 0x07, 0x0c, 0x01, 0x06, 0x0b,
};
static const uint8_t mix1[16] = {
        0x05, 0x0a, 0x0f, 0x00, 0x09, 0x0e, 0x03, 0x04,
        0x0d, 0x02, 0x07, 0x08, 0x01, 0x06, 0x0b, 0x0c,
};
static const uint8_t mix2[16] = {
        0x0a, 0x0f, 0x00, 0x05, 0x0e, 0x03, 0x04, 0x09,
        0x02, 0x07, 0x08, 0x0d, 0x06, 0x0b, 0x0c, 0x01,
};
static const uint8_t mix3[16] = {
        0x0f, 0x00, 0x05, 0x0a, 0x03, 0x04, 0x09, 0x0e,
        0x07, 0x08, 0x0d, 0x02, 0x0b, 0x0c, 0x01, 0x06,
};
#define PHI63 0x6e              /* the S-box constant 0x63 in the tower field */

typedef struct { v16i8 inv, inva; } inv_t;

#define LOAD(t)       __builtin_msa_ld_b((void *)(t), 0)
#define STORE(p, v)   __builtin_msa_st_b((v16i8)(v), (void *)(p), 0)
#define LOOK(t, i)    ((v16u8)__builtin_msa_vshf_b((v16i8)(i), t, t))        /* t[i], 0 for infinity */
#define MOVE(order, v) ((v16u8)__builtin_msa_vshf_b(order, (v16i8)(v), (v16i8)(v)))
#define LOW(x)        __builtin_msa_andi_b(x, 15)
#define HIGH(x)       ((v16u8)__builtin_msa_srli_b((v16i8)(x), 4))
#define XOR(x, c)     __builtin_msa_xori_b(x, c)

static inline v16u8 tower(v16u8 x)
{
        return LOOK(LOAD(in_lo), LOW(x)) ^ LOOK(LOAD(in_hi), HIGH(x));
}

/* 1/x as the two indexes u and t into an output table pair */
static inline void invert(const inv_t *c, v16u8 x, v16u8 *u, v16u8 *t)
{
        v16u8 k = LOW(x), i = HIGH(x), j = i ^ k, ak = LOOK(c->inva, k);

        *u = LOOK(c->inv, LOOK(c->inv, i) ^ ak) ^ j;
        *t = LOOK(c->inv, LOOK(c->inv, j) ^ ak) ^ i;
}

void ccm_msa_set_key(struct ccm_msa_key *key, const uint32_t *rk)
{
        int i;

        for (i = 0; i < 11; i++) {
                v16u8 k = (v16u8)LOAD(rk + 4 * i);

                if (i == 10) {
                        k = XOR(k, 0x63);
                } else if (i) {
                        k = XOR(tower(k), PHI63);
                }
                STORE(key->k[i], k);
        }
}

/* Both blocks through all rounds */
static inline void two_blocks(const struct ccm_msa_key *key, v16u8 *x, v16u8 *y)
{
        const inv_t c = { LOAD(inv), LOAD(inva) };
        const v16i8 au = LOAD(s1_u), at = LOAD(s1_t), bu = LOAD(s2_u), bt = LOAD(s2_t);
        const v16i8 m0 = LOAD(mix0), m1 = LOAD(mix1), m2 = LOAD(mix2), m3 = LOAD(mix3);
        const v16i8 ou = LOAD(out_u), ot = LOAD(out_t);
        v16u8 k = (v16u8)LOAD(key->k[0]), p = tower(*x ^ k), q = tower(*y ^ k);
        v16u8 pu, pt, qu, qt, p1, p2, q1, q2;
        int r;

        for (r = 1; r < 10; r++) {
                k = (v16u8)LOAD(key->k[r]);
                invert(&c, p, &pu, &pt);
                invert(&c, q, &qu, &qt);
                p1 = LOOK(au, pu) ^ LOOK(at, pt);       /* S(x) */
                q1 = LOOK(au, qu) ^ LOOK(at, qt);
                p2 = LOOK(bu, pu) ^ LOOK(bt, pt);       /* 2 S(x) */
                q2 = LOOK(bu, qu) ^ LOOK(bt, qt);
                /* ShiftRows and MixColumns: 2a + 3b + c + d */
                p = MOVE(m0, p2) ^ MOVE(m1, p1 ^ p2) ^ MOVE(m2, p1) ^ MOVE(m3, p1) ^ k;
                q = MOVE(m0, q2) ^ MOVE(m1, q1 ^ q2) ^ MOVE(m2, q1) ^ MOVE(m3, q1) ^ k;
        }
        k = (v16u8)LOAD(key->k[10]);
        invert(&c, p, &pu, &pt);
        invert(&c, q, &qu, &qt);
        *x = MOVE(m0, LOOK(ou, pu) ^ LOOK(ot, pt)) ^ k;
        *y = MOVE(m0, LOOK(ou, qu) ^ LOOK(ot, qt)) ^ k;
}

void ccm_msa_run(const struct ccm_msa_key *key, int encrypt, uint32_t *mac,
                 const uint32_t *ctr, uint32_t i, unsigned char *p, size_t n)
{
        v16u8 y = (v16u8)LOAD(mac), base = (v16u8)LOAD(ctr), s, t, data;
        size_t j;

#define COUNTER(i) ((v16u8)__builtin_msa_insert_w((v4i32)base, 3, (int)(ctr[3] ^ __builtin_bswap32(i))))
        if (!n) {
                return;
        }
        if (encrypt) {
                for (j = 0; j < n; j++, p += 16) {
                        data = (v16u8)LOAD(p);
                        s = COUNTER(i++);
                        y ^= data;
                        two_blocks(key, &s, &y);
                        STORE(p, data ^ s);
                }
        } else {
                /* The check needs the decrypted block: it runs beside the counter of the next one */
                s = COUNTER(i++);
                t = s;
                two_blocks(key, &s, &t);
                for (j = 0; j < n; j++, p += 16) {
                        data = (v16u8)LOAD(p) ^ s;
                        STORE(p, data);
                        s = COUNTER(i++);
                        y ^= data;
                        two_blocks(key, &s, &y);
                }
        }
        STORE(mac, y);
}
#endif
