/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Disco: AES-128-CCM for the MIPS vector unit (MSA), used by aes128ccm.c */
#ifndef AES128CCM_MSA_H
#define AES128CCM_MSA_H
#include <stddef.h>
#include <stdint.h>

#if defined(__mips__) && defined(__MIPSEL__)
#define CCM_HAVE_MSA 1

struct ccm_msa_key {
        uint8_t k[11][16];
} __attribute__((aligned(16)));

/* rk: the 44 words of the ordinary key schedule */
void ccm_msa_set_key(struct ccm_msa_key *key, const uint32_t *rk);
/* n whole blocks at p, in place. mac: the authentication state. ctr: the counter block with a counter of 0, i: the first
 * counter to use. All as little-endian words. */
void ccm_msa_run(const struct ccm_msa_key *key, int encrypt, uint32_t *mac,
                 const uint32_t *ctr, uint32_t i, unsigned char *p, size_t n);
#endif
#endif
