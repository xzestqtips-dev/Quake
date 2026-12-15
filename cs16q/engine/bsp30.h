/* cs16q: GoldSrc BSP30 map format + validator.
 * No engine dependencies. Little-endian only; the file is used in place (zero copy).
 * Everything Bsp30_Load accepts is safe to walk with the arrays in bsp30_t: every index
 * (planes, edges, texinfo, children, leafs, marksurfaces, lightmap and vis offsets) is range-checked. */
#ifndef CS16Q_BSP30_H
#define CS16Q_BSP30_H

#define BSP30_VERSION 30

enum { B30_ENTITIES, B30_PLANES, B30_TEXTURES, B30_VERTEXES, B30_VISIBILITY, B30_NODES, B30_TEXINFO,
	B30_FACES, B30_LIGHTING, B30_CLIPNODES, B30_LEAFS, B30_MARKSURFACES, B30_EDGES, B30_SURFEDGES,
	B30_MODELS, B30_NUMLUMPS };

#define B30_MAX_MAP_HULLS 4
#define B30_MAXLIGHTMAP   4
#define B30_MAX_FACE_EXTENT 18   /* lightmap luxels per axis: (maxs-mins)/16 + 1 */

/* contents (same numbers as Quake, plus GoldSrc water currents) */
#define B30_CONTENTS_EMPTY -1
#define B30_CONTENTS_SOLID -2
#define B30_CONTENTS_WATER -3
#define B30_CONTENTS_SLIME -4
#define B30_CONTENTS_LAVA  -5
#define B30_CONTENTS_SKY   -6

typedef struct { int fileofs, filelen; } b30lump_t;
typedef struct { int version; b30lump_t lumps[B30_NUMLUMPS]; } b30header_t;                  /* 124 */
typedef struct { float normal[3], dist; int type; } b30plane_t;                              /* 20 */
typedef struct { float point[3]; } b30vertex_t;                                              /* 12 */
typedef struct { int planenum; short children[2], mins[3], maxs[3]; unsigned short firstface, numfaces; } b30node_t; /* 24 */
typedef struct { float vecs[2][4]; int miptex, flags; } b30texinfo_t;                        /* 40 */
typedef struct { unsigned short planenum; short side; int firstedge; short numedges, texinfo;
	unsigned char styles[B30_MAXLIGHTMAP]; int lightofs; } b30face_t;                          /* 20 */
typedef struct { int planenum; short children[2]; } b30clipnode_t;                           /* 8 */
typedef struct { int contents, visofs; short mins[3], maxs[3]; unsigned short firstmarksurface, nummarksurfaces;
	unsigned char ambient[4]; } b30leaf_t;                                                    /* 28 */
typedef struct { unsigned short v[2]; } b30edge_t;                                           /* 4 */
typedef struct { float mins[3], maxs[3], origin[3]; int headnode[B30_MAX_MAP_HULLS], visleafs, firstface, numfaces; } b30model_t; /* 64 */

typedef struct {
	const unsigned char *data; int len;
	const char *entities; int entitieslen;                 /* text, not guaranteed NUL-terminated: use entitieslen */
	const b30plane_t *planes;         int numplanes;
	const b30vertex_t *vertexes;      int numvertexes;
	const b30node_t *nodes;           int numnodes;
	const b30texinfo_t *texinfo;      int numtexinfo;
	const b30face_t *faces;           int numfaces;
	const b30clipnode_t *clipnodes;   int numclipnodes;
	const b30leaf_t *leafs;           int numleafs;
	const unsigned short *marksurfaces; int nummarksurfaces;
	const b30edge_t *edges;           int numedges;
	const int *surfedges;             int numsurfedges;
	const b30model_t *models;         int nummodels;
	const unsigned char *visibility;  int visibilitylen;
	const unsigned char *lighting;    int lightinglen;     /* RGB: 3 bytes per luxel */
	const unsigned char *texdata;     int texdatalen;      /* lump: int nummiptex, int dataofs[n], then miptex data */
	int nummiptex;
} bsp30_t;

/* NULL on success, else a static message naming the problem. */
const char *Bsp30_Load (bsp30_t *b, const void *data, int len);

/* Miptex n inside the texture lump: pointer + length for Wad3_MiptexFromBuffer. Returns 0 if the entry is
 * external (dataofs == -1, the pixels live in a WAD named by the "wad" key in worldspawn) or out of range. */
int Bsp30_Miptex (const bsp30_t *b, int n, const unsigned char **data, int *len);

/* Value of `key` in the first entity (worldspawn) into out; returns 1 if found. Used for "wad" and "skyname". */
int Bsp30_WorldKey (const bsp30_t *b, const char *key, char *out, int outsize);

/* Vertex i of face f (follows surfedges); only valid after Bsp30_Load returned NULL. */
const b30vertex_t *Bsp30_FaceVertex (const bsp30_t *b, const b30face_t *f, int i);

/* Lightmap extents of a face in luxels (texture-space mins/maxs snapped to 16 units). Returns 0 and leaves
 * the outputs alone if the face is too big for a lightmap (> B30_MAX_FACE_EXTENT). */
int Bsp30_FaceExtents (const bsp30_t *b, const b30face_t *f, int texmins[2], int extents[2]);

/* PVS decode for leaf `leaf` (RLE) into out[(numleafs+7)/8]; all-visible if the leaf has no vis data. */
void Bsp30_DecompressVis (const bsp30_t *b, const b30leaf_t *leaf, unsigned char *out, int outbytes);

/* Walk the BSP tree of model 0 to the leaf containing p. */
const b30leaf_t *Bsp30_PointInLeaf (const bsp30_t *b, const float p[3]);

#endif
