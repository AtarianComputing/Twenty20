/*
 * Twenty20 engine: the backup set format.
 *
 * A set is a folder (or FTP directory) of files with 8.3 names:
 *   SET.INF        set header, text
 *   S0000001.SEG   segments: append-only, never rewritten
 *   CATALOG.CAT    the catalog (an index of everything in the segments)
 *
 * Segment: a 32-byte header, then records. All numbers are big-endian.
 *
 *   header   "T20SEG" 0 1 | set id (8) | segment u32 | session u32 |
 *            created s64 (Unix time) | reserved u32
 *   record   magic "T20R" | type u8 | flags u8 | reserved u16 |
 *            meta_len u32 | data_len u64 | meta | hdr_crc u32 |
 *            data | data_crc u32
 *
 * hdr_crc covers the record from its magic to the end of meta; data_crc
 * covers the data as stored. Every file record carries its full path, so
 * the catalog can always be rebuilt from the segments.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef T20_FORMAT_H
#define T20_FORMAT_H

#define T20_SEG_MAGIC     "T20SEG\0\1"
#define T20_SEG_HDR_LEN   32
#define T20_REC_MAGIC     0x54323052u      /* "T20R" */
#define T20_REC_FIXED     20               /* magic..data_len */

#define T20_CAT_MAGIC     "T20CAT\0\1"
#define T20_SET_INF       "SET.INF"
#define T20_CATALOG       "CATALOG.CAT"
#define T20_CATALOG_BAK   "CATALOG.BAK"

/* record types */
enum {
    T20_REC_FILE = 1,      /* meta: file meta; data: the file */
    T20_REC_SYMLINK = 2,   /* meta: file meta; data: the link target */
    T20_REC_SNAPSHOT = 3,  /* meta: snapshot meta; data: entries */
    T20_REC_END = 4        /* meta: session summary; no data. Marks a complete session */
};

/* record flags */
#define T20_RF_COMPRESSED  0x01   /* (later) data is compressed */
#define T20_RF_INCOMPLETE  0x02   /* the file shrank while it was read; padded */

/* entry and file types */
enum { T20_T_FILE = 1, T20_T_DIR = 2, T20_T_SYMLINK = 3 };

/* no stored copy (a folder, or a file that could not be read) */
#define T20_NOSEG 0u

/* segment names: S0000001.SEG .. S9999999.SEG */
#define T20_SEG_NAME_FMT "S%07lu.SEG"
#define T20_SEG_CUT_FMT  "S%07lu.CUT"    /* unfinished segment, put aside */

#endif
