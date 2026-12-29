/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* net.c: functions used by other modules. */
#ifndef DISCSHELF_NET_H
#define DISCSHELF_NET_H
#include <stdint.h>

int ds_config_read(const char *, int, char *, size_t);
void ds_card_flush(int fd, uint64_t *flushed, uint64_t pos);

#endif
