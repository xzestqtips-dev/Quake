/* cs16q: GoldSrc studio model (IDST v10, "MDL") format + validator.
 * No engine dependencies, so it also builds in tests/studio_test.c.
 * Little-endian only (arm64/x86): files are used in place, never byte-swapped.
 * Everything Studio_Validate accepts is safe to walk with the accessors below. */
#ifndef CS16Q_STUDIO_H
#define CS16Q_STUDIO_H

#define IDSTUDIOHEADER   (('T'<<24)+('S'<<16)+('D'<<8)+'I')   /* "IDST" */
#define IDSEQGRPHEADER   (('Q'<<24)+('S'<<16)+('D'<<8)+'I')   /* "IDSQ" */
#define STUDIO_VERSION   10

#define STUDIO_MAXBONES        128
#define STUDIO_MAXCONTROLLERS  8
#define STUDIO_MAXSEQUENCES    1024
#define STUDIO_MAXSEQGROUPS    32
#define STUDIO_MAXTEXTURES     100
#define STUDIO_MAXSKINREF      1024
#define STUDIO_MAXSKINFAMILIES 64
#define STUDIO_MAXBODYPARTS    32
#define STUDIO_MAXMODELS       64
#define STUDIO_MAXMESHES       256
#define STUDIO_MAXHITBOXES     256
#define STUDIO_MAXATTACH       64
#define STUDIO_MAXFRAMES       4096
#define STUDIO_MAXBLENDS       16
#define STUDIO_MAXTEXDIM       2048

#define STUDIO_NF_FLATSHADE  0x0001
#define STUDIO_NF_CHROME     0x0002
#define STUDIO_NF_FULLBRIGHT 0x0004
#define STUDIO_NF_MASKED     0x0040   /* palette index 255 is transparent */

typedef struct { int id, version; char name[64]; int length;
	float eyeposition[3], min[3], max[3], bbmin[3], bbmax[3];
	int flags;
	int numbones, boneindex;
	int numbonecontrollers, bonecontrollerindex;
	int numhitboxes, hitboxindex;
	int numseq, seqindex;
	int numseqgroups, seqgroupindex;
	int numtextures, textureindex, texturedataindex;
	int numskinref, numskinfamilies, skinindex;
	int numbodyparts, bodypartindex;
	int numattachments, attachmentindex;
	int soundtable, soundindex, soundgroups, soundgroupindex;
	int numtransitions, transitionindex;
} studiohdr_t;                                              /* 244 */

typedef struct { int id, version; char name[64]; int length; } studioseqhdr_t;   /* 76 */

typedef struct { char name[32]; int parent, flags, bonecontroller[6];
	float value[6], scale[6]; } mstudiobone_t;                                     /* 112 */
typedef struct { int bone, type; float start, end; int rest, index; } mstudiobonecontroller_t; /* 24 */
typedef struct { int bone, group; float bbmin[3], bbmax[3]; } mstudiobbox_t;         /* 32 */
typedef struct { char label[32]; char name[64]; int unused1, unused2; } mstudioseqgroup_t; /* 104 */
typedef struct { char label[32]; float fps; int flags, activity, actweight;
	int numevents, eventindex, numframes, numpivots, pivotindex, motiontype, motionbone;
	float linearmovement[3]; int automoveposindex, automoveangleindex;
	float bbmin[3], bbmax[3];
	int numblends, animindex, blendtype[2]; float blendstart[2], blendend[2];
	int blendparent, seqgroup, entrynode, exitnode, nodeflags, nextseq; } mstudioseqdesc_t; /* 176 */
typedef struct { int frame, event, type; char options[64]; } mstudioevent_t;         /* 76 */
typedef struct { float org[3]; int start, end; } mstudiopivot_t;                     /* 20 */
typedef struct { char name[32]; int type, bone; float org[3], vectors[3][3]; } mstudioattachment_t; /* 88 */
typedef struct { unsigned short offset[6]; } mstudioanim_t;                          /* 12 */
typedef union { struct { unsigned char valid, total; } num; short value; } mstudioanimvalue_t;
typedef struct { char name[64]; int flags, width, height, index; } mstudiotexture_t; /* 80 */
typedef struct { char name[64]; int nummodels, base, modelindex; } mstudiobodyparts_t; /* 76 */
typedef struct { char name[64]; int type; float boundingradius;
	int nummesh, meshindex, numverts, vertinfoindex, vertindex,
	    numnorms, norminfoindex, normindex, numgroups, groupindex; } mstudiomodel_t; /* 112 */
typedef struct { int numtris, triindex, skinref, numnorms, normindex; } mstudiomesh_t; /* 20 */

/* Bone hierarchy derived from mstudiobone_t.parent. Bones are stored parent-before-child, so index
 * order is already a valid transform order. -1 means none. Roots are linked through nextsibling
 * starting at firstroot, children through firstchild/nextsibling, both in ascending bone order. */
typedef struct {
	int numbones;
	int firstroot;
	short parent[STUDIO_MAXBONES];
	short firstchild[STUDIO_MAXBONES];
	short nextsibling[STUDIO_MAXBONES];
	unsigned char depth[STUDIO_MAXBONES];	/* roots are 0 */
} studio_bonetree_t;

/* The loaded set of files. Glue code fills the pointers, then calls Studio_Validate. */
typedef struct studio_s {
	const unsigned char *data;  int size;            /* main file */
	const unsigned char *tex;   int texsize;         /* texture file ("<name>T.mdl"), or NULL = main file */
	const unsigned char *seq[STUDIO_MAXSEQGROUPS];   /* [0] = main file; others "<name>NN.mdl" */
	int seqsize[STUDIO_MAXSEQGROUPS];
	int gltex[STUDIO_MAXTEXTURES];                   /* GL texture numbers (set by gl_studio.c) */
	studio_bonetree_t bones;                         /* filled by Studio_BuildBoneTree */
} studio_t;

#define STUDIO_HDR(s)   ((const studiohdr_t *)(s)->data)
/* header of the file the textures live in (T file or main) */
#define STUDIO_TEXHDR(s) ((const studiohdr_t *)((s)->tex ? (s)->tex : (s)->data))

/* Cheap pass over the main file: magic, version, counts, array bounds. Use it to learn which
 * extra files to load. Returns NULL if ok, else a static error string. */
const char *Studio_CheckHeader (const unsigned char *data, int size);
/* True if the textures are in a separate "<name>T.mdl". */
int Studio_NeedsTextureFile (const unsigned char *data);
/* Full pass over everything (bones, meshes, tri commands, textures, animation runs). */
const char *Studio_Validate (const studio_t *s);

/* Fill s->bones. Call once after Studio_Validate returned NULL. */
void Studio_BuildBoneTree (studio_t *s);
/* 1 if `ancestor` is `bone` itself or one of its parents. */
int Studio_BoneHasAncestor (const studio_bonetree_t *t, int bone, int ancestor);

/* Accessors; only valid after Studio_Validate returned NULL. */
const mstudiobone_t       *Studio_Bone (const studio_t *s, int i);
const mstudioseqdesc_t    *Studio_Seq (const studio_t *s, int i);
const mstudiobodyparts_t  *Studio_BodyPart (const studio_t *s, int i);
const mstudiomodel_t      *Studio_BodyModel (const studio_t *s, int bodypart, int body); /* NULL if empty */
const mstudiomesh_t       *Studio_Mesh (const studio_t *s, const mstudiomodel_t *m, int i);
const short               *Studio_MeshCmds (const studio_t *s, const mstudiomesh_t *m);
const float               *Studio_ModelVerts (const studio_t *s, const mstudiomodel_t *m);
const float               *Studio_ModelNorms (const studio_t *s, const mstudiomodel_t *m);
const unsigned char       *Studio_ModelVertBones (const studio_t *s, const mstudiomodel_t *m);
const mstudiotexture_t    *Studio_Texture (const studio_t *s, int i);
const unsigned char       *Studio_TextureData (const studio_t *s, int i);   /* w*h indices, then 256 RGB */
const short               *Studio_SkinRef (const studio_t *s, int family);  /* numskinref shorts */
/* Animation for sequence q, blend b: numbones mstudioanim_t. */
const mstudioanim_t       *Studio_SeqAnims (const studio_t *s, const mstudioseqdesc_t *q, int blend);
/* Raw value of channel ch (0..2 pos, 3..5 rot) at frame (0..numframes-1). 0 if channel is unanimated. */
short Studio_AnimValue (const mstudioanim_t *a, int ch, int frame);

/* ---- pose (studio_pose.c) ---- */
#define STUDIO_LOOPING 0x0001   /* mstudioseqdesc_t.flags */

/* Bone-to-model matrices (3x4, row-major, column 3 = translation) for sequence `seq` at `frame`
 * (fractional; looping sequences wrap, others clamp to the last frame). Interpolates between frames.
 *   blend[0..1]   0..255 blend weights (numblends 2: blend[0]; 4: bilinear blend[0],blend[1];
 *                 other counts: N-way along blend[0])
 *   controller[4] 0..255 bone controllers 0..3 (set to 127 for neutral), mouth 0..255
 * Only valid after Studio_Validate + Studio_BuildBoneTree. */
void Studio_SetupBones (const studio_t *s, int seq, float frame,
	const unsigned char blend[2], const unsigned char controller[4], unsigned char mouth,
	float out[STUDIO_MAXBONES][3][4]);

/* A pose before it is turned into matrices: per-bone local position and rotation quaternion.
 * Poses can be blended (crossfades) and only then converted. ~3.5 KB, so keep them off the stack. */
typedef struct { float pos[STUDIO_MAXBONES][3]; float quat[STUDIO_MAXBONES][4]; } studio_pose_t;

/* Same sampling as Studio_SetupBones, but stops at the local pose. Not reentrant. */
void Studio_SamplePose (const studio_t *s, int seq, float frame,
	const unsigned char blend[2], const unsigned char controller[4], unsigned char mouth,
	studio_pose_t *out);
/* out = a * (1-w) + b * w for the first numbones bones (slerp for rotations). w is clamped to 0..1.
 * out may be a or b. */
void Studio_BlendPoses (const studio_pose_t *a, const studio_pose_t *b, float w, int numbones, studio_pose_t *out);
/* Walk the bone tree and build bone-to-model matrices from a pose. Needs Studio_BuildBoneTree. */
void Studio_PoseToMatrices (const studio_t *s, const studio_pose_t *pose, float out[STUDIO_MAXBONES][3][4]);

/* ---- draw list (studio_draw.c) ---- */
/* One vertex, already transformed to model space. light is 0..1 brightness (see studio_light_t). */
typedef struct { float pos[3]; float st[2]; float light; } studio_vert_t;
/* One run of the mesh's triangle commands: verts[first .. first+count-1] as a strip or a fan. */
typedef struct { int texture;      /* index into the texture file's textures (s->gltex[texture]) */
	int flags;                     /* STUDIO_NF_* of that texture */
	int fan;                       /* 1 = triangle fan, 0 = triangle strip */
	int first, count; } studio_batch_t;
typedef struct {
	float ambient;                 /* 0..1 */
	float shade;                   /* 0..1, added in full when a normal faces the light */
	float tolight[3];              /* unit vector in MODEL space pointing toward the light */
} studio_light_t;

/* How much room Studio_BuildDraw needs for this body value. Returns 1 ok, 0 nothing to draw. */
int Studio_CountDraw (const studio_t *s, int body, int *numverts, int *numbatches);
/* Transform + skin + light every vertex of body `body` with skin family `skin` using the bone
 * matrices from Studio_SetupBones. Fills verts[maxverts] and batches[maxbatches]. Returns the number
 * of batches written, or -1 if either array is too small (size them with Studio_CountDraw). */
int Studio_BuildDraw (const studio_t *s, int body, int skin, const float bones[STUDIO_MAXBONES][3][4],
	const studio_light_t *light, studio_vert_t *verts, int maxverts, studio_batch_t *batches, int maxbatches,
	int *numverts);

#endif
