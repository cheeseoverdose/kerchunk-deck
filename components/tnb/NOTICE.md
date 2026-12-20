<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The Kerchunk Deck Authors -->
# Modules from Tramper Nav Basic

The folders `ballistics/`, `navigate/`, `aprs/`, `position/` and `weather/` are unchanged copies of the same files in
Tramper Nav Basic (github.com/cheeseoverdose/tramper-nav-basic, branch `tramper-nav`, commit 90ebfed), the
DM-32UV firmware built on RadioFoundry. They are MIT licensed; their SPDX and copyright lines stay as they are, and
`LICENSE` in this repository carries the RadioFoundry and Tramper Nav Basic notices.

`shim/` stands in for the parts of RadioFoundry they expect around them: `config.h` (the build switches),
`board.h` (the data flash) and `storage/storage.h` (locking and sector writes). The T-Deck implements them in
`main/tnb_glue.c` on a raw flash partition; the host build implements them in RAM.

To take a fix from Tramper Nav Basic, copy the file over; keep these copies identical so both radios behave alike.
