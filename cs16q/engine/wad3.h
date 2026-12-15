/* cs16q: GoldSrc WAD3 texture archive + miptex decoder.
 * No engine dependencies. Little-endian only; the file is used in place.
 * Everything Wad3_Open accepts is safe to walk with the accessors below. */
#ifndef CS16Q_WAD3_H
#define CS16Q_WAD3_H

#define WAD3_ID          (('3'<<24)+('D'<<16)+('A'<<8)+'W')   /* "WAD3" */
#define WAD3_TYPE_MIPTEX 0x43
#define WAD3_TYPE_FONT   0x46
#define WAD3_MAXLUMPS    16384
#define WAD3_MAXTEXDIM   4096

typedef struct { int filepos, disksize, size; char type, compression; short pad; char name[16]; } wad3lump_t; /* 32 */
typedef struct { char name[16]; unsigned width, height; unsigned offsets[4]; } miptex3_t;                    /* 40 */

typedef struct {
	const unsigned char *data; int len;
	int numlumps; const wad3lump_t *lumps;
} wad3_t;

/* A decoded miptex: pixels[0..3] are the four mip levels (palette indices), palette is 256 RGB triples. */
typedef struct {
	char name[17]; int width, height;
	const unsigned char *pixels[4];
	const unsigned char *palette;     /* NULL if the file has no embedded palette */
	int masked;                       /* name starts with '{': index 255 is transparent */
} wad3tex_t;

/* NULL on success, else a static message naming the problem. */
const char *Wad3_Open (wad3_t *w, const void *data, int len);
/* Case-insensitive lookup; -1 if absent. */
int Wad3_Find (const wad3_t *w, const char *name);
/* Decode lump `index` (must be a miptex). Returns NULL or an error message. */
const char *Wad3_Miptex (const wad3_t *w, int index, wad3tex_t *out);
/* Decode a miptex stored inside a BSP (same layout, buffer is just that texture). */
const char *Wad3_MiptexFromBuffer (const void *data, int len, wad3tex_t *out);

#endif
