/*
 * Twenty20 engine: Fast compression.
 *
 * A compressed record's data is a row of blocks, each holding up to 64 KB of
 * the file:
 *
 *   u32 head | payload        head bit 31: the payload is the block as it
 *                             is (it didn't get smaller); bits 0-30: the
 *                             payload's length
 *
 * The payload of a packed block is a byte-oriented LZ77 code:
 *
 *   token      high 4 bits: literal count, low 4 bits: match length - 4;
 *              15 in either means more length bytes follow (each 255 adds
 *              255 and goes on; a smaller one ends it)
 *   literals
 *   offset     u16 big-endian, 1..65535 back (absent after the last
 *              literals of a block)
 *
 * It is quick to decode on a 68030 and needs no tables.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_COMPRESS_H
#define T20_COMPRESS_H

#include <stddef.h>
#include <stdint.h>

#define T20_LZ_BLOCK      65536u
#define T20_LZ_RAW        0x80000000u
/* files larger than this are stored as they are (a whole file is packed in
 * memory, so the record's length is known before it is written) */
#define T20_COMPRESS_MAX  (2ul * 1024 * 1024)

/* worth trying: not already compressed (ZIP, LZH, JPG, MP3...) */
int t20_compressible(const char *name);

/* the most a block of n bytes can take packed */
size_t t20_lz_bound(size_t n);
/* pack n bytes (n <= T20_LZ_BLOCK); returns the packed length, or 0 when
 * it would not be smaller */
size_t t20_lz_pack(const uint8_t *in, size_t n, uint8_t *out, size_t cap);
/* unpack; returns the length, or -1 if the data is damaged */
long t20_lz_unpack(const uint8_t *in, size_t n, uint8_t *out, size_t cap);

/* a whole file's data as blocks (above): returns the length, or 0 when
 * packing would save less than 3%. *out is allocated. */
size_t t20_pack_blocks(const uint8_t *in, size_t n, uint8_t **out);

#endif
