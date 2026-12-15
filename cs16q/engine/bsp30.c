/* cs16q: BSP30 loader/validator. See bsp30.h. */
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "bsp30.h"

static int rd (const void *p) { int v; memcpy (&v, p, 4); return v; }

/* Locate a lump, check size is a multiple of the record size. */
static const char *Lump (bsp30_t *b, int which, int recsize, const void **ptr, int *count)
{
	b30lump_t l;
	memcpy (&l, b->data + 4 + which * 8, 8);
	if (l.fileofs < 0 || l.filelen < 0 || l.fileofs > b->len || l.filelen > b->len - l.fileofs)
		return "bsp30: lump outside file";
	if (recsize > 1 && l.filelen % recsize) return "bsp30: lump size is not a whole number of records";
	if (recsize > 1 && (l.fileofs & 3)) return "bsp30: lump not 4-byte aligned";
	*ptr = b->data + l.fileofs;
	*count = recsize > 1 ? l.filelen / recsize : l.filelen;
	return NULL;
}

#define GET(which, type, field, cnt) do { \
		const void *p_; const char *e_ = Lump (b, which, sizeof (type), &p_, &b->cnt); \
		if (e_) return e_; \
		b->field = (const type *)p_; \
	} while (0)

const char *Bsp30_Load (bsp30_t *b, const void *data, int len)
{
	const void *p; const char *e; int i, j;
	memset (b, 0, sizeof *b);
	if (!data || len < (int)sizeof (b30header_t)) return "bsp30: file too short";
	b->data = (const unsigned char *)data; b->len = len;
	if (rd (data) != BSP30_VERSION) return "bsp30: version is not 30";

	if ((e = Lump (b, B30_ENTITIES, 1, &p, &b->entitieslen))) return e;
	b->entities = (const char *)p;
	GET (B30_PLANES, b30plane_t, planes, numplanes);
	GET (B30_VERTEXES, b30vertex_t, vertexes, numvertexes);
	GET (B30_NODES, b30node_t, nodes, numnodes);
	GET (B30_TEXINFO, b30texinfo_t, texinfo, numtexinfo);
	GET (B30_FACES, b30face_t, faces, numfaces);
	GET (B30_CLIPNODES, b30clipnode_t, clipnodes, numclipnodes);
	GET (B30_LEAFS, b30leaf_t, leafs, numleafs);
	GET (B30_MARKSURFACES, unsigned short, marksurfaces, nummarksurfaces);
	GET (B30_EDGES, b30edge_t, edges, numedges);
	GET (B30_SURFEDGES, int, surfedges, numsurfedges);
	GET (B30_MODELS, b30model_t, models, nummodels);
	if ((e = Lump (b, B30_VISIBILITY, 1, &p, &b->visibilitylen))) return e;
	b->visibility = (const unsigned char *)p;
	if ((e = Lump (b, B30_LIGHTING, 1, &p, &b->lightinglen))) return e;
	b->lighting = (const unsigned char *)p;
	if ((e = Lump (b, B30_TEXTURES, 1, &p, &b->texdatalen))) return e;
	b->texdata = (const unsigned char *)p;

	if (b->nummodels < 1) return "bsp30: no models";
	if (b->numleafs < 1 || b->numnodes < 1) return "bsp30: no leafs or nodes";
	if (b->numleafs > 65536) return "bsp30: too many leafs";

	/* texture lump header */
	if (b->texdatalen >= 4)
	{
		int n = rd (b->texdata);
		if (n < 0 || (long)n * 4 + 4 > b->texdatalen) return "bsp30: bad miptex directory";
		b->nummiptex = n;
	}
	for (i = 0; i < b->numtexinfo; i++)
		if (b->texinfo[i].miptex < 0 || b->texinfo[i].miptex >= b->nummiptex) return "bsp30: texinfo miptex out of range";

	for (i = 0; i < b->numvertexes; i++)
		for (j = 0; j < 3; j++) if (!(fabs (b->vertexes[i].point[j]) < 1e7f)) return "bsp30: bad vertex";
	for (i = 0; i < b->numplanes; i++)
		for (j = 0; j < 3; j++) if (!(fabs (b->planes[i].normal[j]) < 1e3f)) return "bsp30: bad plane normal";

	for (i = 0; i < b->numedges; i++)
		if (b->edges[i].v[0] >= b->numvertexes || b->edges[i].v[1] >= b->numvertexes) return "bsp30: edge vertex out of range";
	for (i = 0; i < b->numsurfedges; i++)
		if (b->surfedges[i] == (int)0x80000000 || abs (b->surfedges[i]) >= b->numedges) return "bsp30: surfedge out of range";

	for (i = 0; i < b->numfaces; i++)
	{
		const b30face_t *f = &b->faces[i];
		if (f->planenum >= b->numplanes) return "bsp30: face plane out of range";
		if (f->texinfo < 0 || f->texinfo >= b->numtexinfo) return "bsp30: face texinfo out of range";
		if (f->numedges < 3 || f->firstedge < 0 || (long)f->firstedge + f->numedges > b->numsurfedges) return "bsp30: face edges out of range";
		if (f->lightofs < -1 || (f->lightofs >= 0 && f->lightofs >= b->lightinglen)) return "bsp30: face lightofs out of range";
	}
	for (i = 0; i < b->nummarksurfaces; i++)
		if (b->marksurfaces[i] >= b->numfaces) return "bsp30: marksurface out of range";

	for (i = 0; i < b->numnodes; i++)
	{
		const b30node_t *n = &b->nodes[i];
		if (n->planenum < 0 || n->planenum >= b->numplanes) return "bsp30: node plane out of range";
		for (j = 0; j < 2; j++)
		{
			int c = n->children[j];
			if (c >= 0 ? c >= b->numnodes : -1 - c >= b->numleafs) return "bsp30: node child out of range";
			if (c == i) return "bsp30: node is its own child";
		}
		if ((long)n->firstface + n->numfaces > b->numfaces) return "bsp30: node faces out of range";
	}
	for (i = 0; i < b->numclipnodes; i++)
	{
		const b30clipnode_t *n = &b->clipnodes[i];
		if (n->planenum < 0 || n->planenum >= b->numplanes) return "bsp30: clipnode plane out of range";
		for (j = 0; j < 2; j++)
			if (n->children[j] >= b->numclipnodes) return "bsp30: clipnode child out of range";
	}
	for (i = 0; i < b->numleafs; i++)
	{
		const b30leaf_t *l = &b->leafs[i];
		if ((long)l->firstmarksurface + l->nummarksurfaces > b->nummarksurfaces) return "bsp30: leaf marksurfaces out of range";
		if (l->visofs < -1 || (l->visofs >= 0 && l->visofs >= b->visibilitylen)) return "bsp30: leaf visofs out of range";
	}
	for (i = 0; i < b->nummodels; i++)
	{
		const b30model_t *m = &b->models[i];
		if (m->firstface < 0 || m->numfaces < 0 || (long)m->firstface + m->numfaces > b->numfaces) return "bsp30: model faces out of range";
		if (m->headnode[0] < 0 || m->headnode[0] >= b->numnodes) return "bsp30: model headnode out of range";
		for (j = 1; j < B30_MAX_MAP_HULLS; j++)
			if (m->headnode[j] >= b->numclipnodes) return "bsp30: model clip headnode out of range";
	}
	/* node tree must be a tree: a walk from each model head may visit at most numnodes*2+8 nodes */
	for (i = 0; i < b->nummodels; i++)
	{
		int stack[256], sp = 0, steps = 0;
		stack[sp++] = b->models[i].headnode[0];
		while (sp)
		{
			int n = stack[--sp];
			if (n < 0) continue;
			if (++steps > b->numnodes * 2 + 8) return "bsp30: node tree has a cycle";
			for (j = 0; j < 2; j++)
			{
				if (sp >= 256) return "bsp30: node tree too deep";
				stack[sp++] = b->nodes[n].children[j];
			}
		}
	}
	return NULL;
}

int Bsp30_Miptex (const bsp30_t *b, int n, const unsigned char **data, int *len)
{
	int ofs, next, i, end;
	if (n < 0 || n >= b->nummiptex) return 0;
	ofs = rd (b->texdata + 4 + n * 4);
	if (ofs < 0 || ofs >= b->texdatalen) return 0;
	end = b->texdatalen;
	for (i = 0; i < b->nummiptex; i++)      /* the lump ends where the next texture starts, or at the lump end */
	{
		next = rd (b->texdata + 4 + i * 4);
		if (next > ofs && next < end) end = next;
	}
	*data = b->texdata + ofs; *len = end - ofs;
	return 1;
}

int Bsp30_WorldKey (const bsp30_t *b, const char *key, char *out, int outsize)
{
	const char *p = b->entities, *end = b->entities + b->entitieslen;
	int klen = (int)strlen (key);
	while (p < end && *p != '{') p++;
	for (; p < end && *p != '}'; p++)
	{
		if (*p == '"')
		{
			const char *ks = ++p, *ke, *vs, *ve;
			while (p < end && *p != '"') p++;
			ke = p;
			while (p < end && *p != '"') p++;      /* p is on closing quote of key */
			p++; while (p < end && *p != '"') p++; /* opening quote of value */
			vs = ++p;
			while (p < end && *p != '"') p++;
			ve = p;
			if (p >= end) return 0;
			if (ke - ks == klen && !memcmp (ks, key, klen))
			{
				int n = (int)(ve - vs);
				if (n >= outsize) n = outsize - 1;
				memcpy (out, vs, n); out[n] = 0;
				return 1;
			}
		}
	}
	return 0;
}

const b30vertex_t *Bsp30_FaceVertex (const bsp30_t *b, const b30face_t *f, int i)
{
	int se = b->surfedges[f->firstedge + i];
	return &b->vertexes[se >= 0 ? b->edges[se].v[0] : b->edges[-se].v[1]];
}

int Bsp30_FaceExtents (const bsp30_t *b, const b30face_t *f, int texmins[2], int extents[2])
{
	float mins[2] = { 1e9f, 1e9f }, maxs[2] = { -1e9f, -1e9f };
	const b30texinfo_t *t = &b->texinfo[f->texinfo];
	int i, j, bmin[2], bmax[2];
	for (i = 0; i < f->numedges; i++)
	{
		const b30vertex_t *v = Bsp30_FaceVertex (b, f, i);
		for (j = 0; j < 2; j++)
		{
			float val = v->point[0] * t->vecs[j][0] + v->point[1] * t->vecs[j][1] + v->point[2] * t->vecs[j][2] + t->vecs[j][3];
			if (val < mins[j]) mins[j] = val;
			if (val > maxs[j]) maxs[j] = val;
		}
	}
	for (i = 0; i < 2; i++)
	{
		bmin[i] = (int)floor (mins[i] / 16); bmax[i] = (int)ceil (maxs[i] / 16);
		if (bmax[i] - bmin[i] > B30_MAX_FACE_EXTENT) return 0;
	}
	for (i = 0; i < 2; i++) { texmins[i] = bmin[i] * 16; extents[i] = (bmax[i] - bmin[i]) * 16; }
	return 1;
}

void Bsp30_DecompressVis (const bsp30_t *b, const b30leaf_t *leaf, unsigned char *out, int outbytes)
{
	const unsigned char *in, *end;
	int row = (b->numleafs + 7) >> 3;
	if (row > outbytes) row = outbytes;
	if (leaf->visofs < 0 || leaf == &b->leafs[0]) { memset (out, 0xff, row); return; }
	in = b->visibility + leaf->visofs; end = b->visibility + b->visibilitylen;
	{
		unsigned char *o = out, *oend = out + row;
		while (o < oend)
		{
			if (in >= end) { memset (o, 0, oend - o); break; }
			if (*in) { *o++ = *in++; continue; }
			if (in + 1 >= end) { memset (o, 0, oend - o); break; }
			{ int c = in[1]; in += 2; while (c-- && o < oend) *o++ = 0; }
		}
	}
}

const b30leaf_t *Bsp30_PointInLeaf (const bsp30_t *b, const float p[3])
{
	int n = b->models[0].headnode[0];
	while (n >= 0)
	{
		const b30node_t *nd = &b->nodes[n];
		const b30plane_t *pl = &b->planes[nd->planenum];
		float d = p[0] * pl->normal[0] + p[1] * pl->normal[1] + p[2] * pl->normal[2] - pl->dist;
		n = nd->children[d < 0];
	}
	return &b->leafs[-1 - n];
}
