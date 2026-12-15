/* cs16q: WAD3 reader. See wad3.h. */
#include <string.h>
#include "wad3.h"

static int rd (const void *p) { int v; memcpy (&v, p, 4); return v; }

static int lower (int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int ieq (const char *a, const char *b, int n)
{
	int i;
	for (i = 0; i < n; i++)
	{
		if (lower ((unsigned char)a[i]) != lower ((unsigned char)b[i])) return 0;
		if (!a[i]) return 1;
	}
	return 1;
}

const char *Wad3_Open (wad3_t *w, const void *data, int len)
{
	const unsigned char *d = (const unsigned char *)data;
	int n, ofs, i;
	memset (w, 0, sizeof *w);
	if (!d || len < 12) return "wad3: file too short";
	if (rd (d) != WAD3_ID) return "wad3: bad id (not WAD3)";
	n = rd (d + 4); ofs = rd (d + 8);
	if (n < 0 || n > WAD3_MAXLUMPS) return "wad3: bad lump count";
	if (ofs < 12 || ofs > len || (long)n * 32 > (long)len - ofs) return "wad3: lump table outside file";
	w->data = d; w->len = len; w->numlumps = n;
	w->lumps = (const wad3lump_t *)(d + ofs);
	for (i = 0; i < n; i++)
	{
		const wad3lump_t *l = &w->lumps[i];
		if (l->filepos < 12 || l->disksize < 0 || l->size < 0 || l->filepos > len || l->disksize > len - l->filepos)
			return "wad3: lump outside file";
		if (l->compression != 0) return "wad3: compressed lumps are not supported";
		if (!memchr (l->name, 0, 16)) return "wad3: lump name not terminated";
	}
	return NULL;
}

int Wad3_Find (const wad3_t *w, const char *name)
{
	int i;
	for (i = 0; i < w->numlumps; i++)
		if (ieq (w->lumps[i].name, name, 16)) return i;
	return -1;
}

const char *Wad3_MiptexFromBuffer (const void *data, int len, wad3tex_t *out)
{
	const unsigned char *d = (const unsigned char *)data;
	unsigned wd, ht, i; long total, pal;
	memset (out, 0, sizeof *out);
	if (!d || len < (int)sizeof (miptex3_t)) return "miptex: too short";
	memcpy (out->name, d, 16); out->name[16] = 0;
	if (!memchr (out->name, 0, 16 + 1)) return "miptex: bad name";
	memcpy (&wd, d + 16, 4); memcpy (&ht, d + 20, 4);
	if (!wd || !ht || wd > WAD3_MAXTEXDIM || ht > WAD3_MAXTEXDIM) return "miptex: bad size";
	if ((wd & 15) || (ht & 15)) return "miptex: size not a multiple of 16";
	out->width = (int)wd; out->height = (int)ht;
	for (i = 0; i < 4; i++)
	{
		unsigned o, sz = (wd >> i) * (ht >> i);
		memcpy (&o, d + 24 + i * 4, 4);
		if (o == 0) return "miptex: external texture (no pixel data in this lump)";
		if (o < sizeof (miptex3_t) || o > (unsigned)len || sz > (unsigned)len - o) return "miptex: mip outside lump";
		out->pixels[i] = d + o;
	}
	/* palette: u16 count (256) then 768 bytes, right after mip 3 */
	total = (long)((wd >> 3) * (ht >> 3));
	pal = (long)rd (d + 36) + total;
	if (pal >= 0 && pal + 2 + 768 <= len && d[pal] == 0 && d[pal + 1] == 1)   /* count == 256 */
		out->palette = d + pal + 2;
	out->masked = out->name[0] == '{';
	return NULL;
}

const char *Wad3_Miptex (const wad3_t *w, int index, wad3tex_t *out)
{
	const wad3lump_t *l;
	if (index < 0 || index >= w->numlumps) return "wad3: lump index out of range";
	l = &w->lumps[index];
	if (l->type != WAD3_TYPE_MIPTEX) return "wad3: lump is not a miptex";
	return Wad3_MiptexFromBuffer (w->data + l->filepos, l->disksize, out);
}
