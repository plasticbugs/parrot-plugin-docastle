// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// dcdips.c -- lib/dips, the settings page and docastle.dip, built with the
// plugin's sources: the Mac's builds (test/host, sim/) take every .c in
// src/, as the cart's build takes this one.
//
// DIPS_NO_CREATE: the menu makes docastle.dip (firmware 1.14, USES dips),
// and the plugin only writes into it. Making the file itself takes fsro's
// fs_create() and its buffers, 14 to 20 KB of RAM, and the plugin had
// 7.5 KB to spare before the page.
#define DIPS_NO_CREATE
#include "dips/dips.c"
#include "dips/dipscard.c"
