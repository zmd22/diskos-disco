/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DISCSHELF_SMB_PUBLISH_H
#define DISCSHELF_SMB_PUBLISH_H

/* Give a finished, synced temporary file its final name, without replacing any
 * existing file. Returns 1 on success, 0 with errno on failure; the temporary
 * file is left alone then. The caller must sync the directory after success.
 *
 * FAT/exFAT on the Disc's 4.4 kernel know neither renameat2(NOREPLACE) nor hard
 * links. There the name is first claimed with an exclusively created empty file,
 * which the plain rename then replaces: no second copy of the data. A power cut
 * between the two steps can leave the empty file behind.
 */
int ds_smb_publish_new(int dir, const char *tmp, const char *name);
#endif
