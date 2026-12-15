/* cs16q: GoldSrc studio model (IDST v10) validator + accessors. See studio.h. */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "studio.h"

typedef char studio_sz_hdr   [(sizeof(studiohdr_t)==244)?1:-1];
typedef char studio_sz_bone  [(sizeof(mstudiobone_t)==112)?1:-1];
typedef char studio_sz_ctl   [(sizeof(mstudiobonecontroller_t)==24)?1:-1];
typedef char studio_sz_bbox  [(sizeof(mstudiobbox_t)==32)?1:-1];
typedef char studio_sz_grp   [(sizeof(mstudioseqgroup_t)==104)?1:-1];
typedef char studio_sz_seq   [(sizeof(mstudioseqdesc_t)==176)?1:-1];
typedef char studio_sz_evt   [(sizeof(mstudioevent_t)==76)?1:-1];
typedef char studio_sz_piv   [(sizeof(mstudiopivot_t)==20)?1:-1];
typedef char studio_sz_att   [(sizeof(mstudioattachment_t)==88)?1:-1];
typedef char studio_sz_anim  [(sizeof(mstudioanim_t)==12)?1:-1];
typedef char studio_sz_tex   [(sizeof(mstudiotexture_t)==80)?1:-1];
typedef char studio_sz_bp    [(sizeof(mstudiobodyparts_t)==76)?1:-1];
typedef char studio_sz_model [(sizeof(mstudiomodel_t)==112)?1:-1];
typedef char studio_sz_mesh  [(sizeof(mstudiomesh_t)==20)?1:-1];
typedef char studio_sz_seqh  [(sizeof(studioseqhdr_t)==76)?1:-1];

static char errbuf[128];

static const char *fail (const char *fmt, ...)
{
	va_list ap;
	va_start (ap, fmt);
	vsnprintf (errbuf, sizeof(errbuf), fmt, ap);
	va_end (ap);
	return errbuf;
}

/* count elements of size el at off inside a blob of size bytes; off must be multiple of align */
static int arr_ok (int off, int count, int el, int size, int align)
{
	if (count == 0) return 1;
	if (count < 0 || off < 0 || (off % align)) return 0;
	return (long long)off + (long long)count * el <= size;
}

#define CHECKARR(what, off, cnt, type, align) \
	if (!arr_ok (off, cnt, (int)sizeof(type), size, align)) \
		return fail ("bad %s array (off %d, count %d, file %d bytes)", what, off, cnt, size)

static const char *check_hdr (const unsigned char *data, int size, int need_main)
{
	const studiohdr_t *h = (const studiohdr_t *)data;

	if (!data || size < (int)sizeof(studiohdr_t)) return fail ("file too small (%d bytes)", size);
	if (h->id != IDSTUDIOHEADER) return fail ("not an IDST file");
	if (h->version != STUDIO_VERSION) return fail ("studio version %d, need %d", h->version, STUDIO_VERSION);
	if (h->numbones < 0 || h->numbones > STUDIO_MAXBONES) return fail ("numbones %d", h->numbones);
	if (h->numbonecontrollers < 0 || h->numbonecontrollers > STUDIO_MAXCONTROLLERS) return fail ("numbonecontrollers %d", h->numbonecontrollers);
	if (h->numhitboxes < 0 || h->numhitboxes > STUDIO_MAXHITBOXES) return fail ("numhitboxes %d", h->numhitboxes);
	if (h->numseq < 0 || h->numseq > STUDIO_MAXSEQUENCES) return fail ("numseq %d", h->numseq);
	if (h->numseqgroups < 0 || h->numseqgroups > STUDIO_MAXSEQGROUPS) return fail ("numseqgroups %d", h->numseqgroups);
	if (h->numtextures < 0 || h->numtextures > STUDIO_MAXTEXTURES) return fail ("numtextures %d", h->numtextures);
	if (h->numskinref < 0 || h->numskinref > STUDIO_MAXSKINREF) return fail ("numskinref %d", h->numskinref);
	if (h->numskinfamilies < 0 || h->numskinfamilies > STUDIO_MAXSKINFAMILIES) return fail ("numskinfamilies %d", h->numskinfamilies);
	if (h->numbodyparts < 0 || h->numbodyparts > STUDIO_MAXBODYPARTS) return fail ("numbodyparts %d", h->numbodyparts);
	if (h->numattachments < 0 || h->numattachments > STUDIO_MAXATTACH) return fail ("numattachments %d", h->numattachments);

	CHECKARR ("texture", h->textureindex, h->numtextures, mstudiotexture_t, 4);
	if (!need_main)
		return NULL;	/* texture file: only the texture table matters */

	if (h->numbones < 1) return fail ("model has no bones");
	if (h->numseq < 1) return fail ("model has no sequences");
	if (h->numseqgroups < 1) return fail ("model has no sequence groups");
	if (h->numbodyparts < 1) return fail ("model has no body parts");
	CHECKARR ("bone", h->boneindex, h->numbones, mstudiobone_t, 4);
	CHECKARR ("bonecontroller", h->bonecontrollerindex, h->numbonecontrollers, mstudiobonecontroller_t, 4);
	CHECKARR ("hitbox", h->hitboxindex, h->numhitboxes, mstudiobbox_t, 4);
	CHECKARR ("sequence", h->seqindex, h->numseq, mstudioseqdesc_t, 4);
	CHECKARR ("seqgroup", h->seqgroupindex, h->numseqgroups, mstudioseqgroup_t, 4);
	CHECKARR ("skin", h->skinindex, h->numskinref * h->numskinfamilies, short, 2);
	CHECKARR ("bodypart", h->bodypartindex, h->numbodyparts, mstudiobodyparts_t, 4);
	CHECKARR ("attachment", h->attachmentindex, h->numattachments, mstudioattachment_t, 4);
	return NULL;
}

const char *Studio_CheckHeader (const unsigned char *data, int size)
{
	return check_hdr (data, size, 1);
}

int Studio_NeedsTextureFile (const unsigned char *data)
{
	const studiohdr_t *h = (const studiohdr_t *)data;
	return h->numtextures == 0 && h->textureindex == 0;
}

/* data + size of sequence group g (0 = main file); NULL if not loaded */
static const unsigned char *seqblob (const studio_t *s, int g, int *size)
{
	if (g == 0) { *size = s->size; return s->data; }
	*size = s->seqsize[g];
	return s->seq[g];
}

/* walk one animation channel's run-length data; it must cover `frames` frames inside the blob */
static const char *check_runs (const unsigned char *blob, int size, int pos, int frames)
{
	int total = 0;
	if (pos < 0 || (pos & 1)) return fail ("anim run misaligned (%d)", pos);
	while (total < frames)
	{
		const mstudioanimvalue_t *v;
		if (pos + 2 > size) return fail ("anim run past end of file");
		v = (const mstudioanimvalue_t *)(blob + pos);
		if (v->num.total == 0) return fail ("anim run with total 0");
		if ((long long)pos + 2 + 2LL * v->num.valid > size) return fail ("anim run data past end of file");
		total += v->num.total;
		pos += 2 + 2 * v->num.valid;
	}
	return NULL;
}

static const char *check_sequences (const studio_t *s)
{
	const studiohdr_t *h = STUDIO_HDR (s);
	const mstudioseqdesc_t *q = (const mstudioseqdesc_t *)(s->data + h->seqindex);
	int i, b, c;

	for (i = 0; i < h->numseq; i++, q++)
	{
		const unsigned char *blob;
		int bsize, animbytes;
		const char *err;

		if (q->numframes < 1 || q->numframes > STUDIO_MAXFRAMES) return fail ("seq %d: numframes %d", i, q->numframes);
		if (q->numblends < 1 || q->numblends > STUDIO_MAXBLENDS) return fail ("seq %d: numblends %d", i, q->numblends);
		if (q->seqgroup < 0 || q->seqgroup >= h->numseqgroups) return fail ("seq %d: seqgroup %d", i, q->seqgroup);
		if (q->numevents < 0 || q->numevents > 1024 ||
		    !arr_ok (q->eventindex, q->numevents, (int)sizeof(mstudioevent_t), s->size, 4))
			return fail ("seq %d: bad events", i);
		if (q->numpivots < 0 || q->numpivots > 256 ||
		    !arr_ok (q->pivotindex, q->numpivots, (int)sizeof(mstudiopivot_t), s->size, 4))
			return fail ("seq %d: bad pivots", i);

		blob = seqblob (s, q->seqgroup, &bsize);
		if (!blob) return fail ("seq %d: sequence group %d file not loaded", i, q->seqgroup);
		animbytes = q->numblends * h->numbones;		/* mstudioanim_t count */
		if (!arr_ok (q->animindex, animbytes, (int)sizeof(mstudioanim_t), bsize, 2))
			return fail ("seq %d: anim table outside group %d file", i, q->seqgroup);

		for (b = 0; b < animbytes; b++)
		{
			int base = q->animindex + b * (int)sizeof(mstudioanim_t);
			const mstudioanim_t *a = (const mstudioanim_t *)(blob + base);
			for (c = 0; c < 6; c++)
			{
				if (!a->offset[c]) continue;
				err = check_runs (blob, bsize, base + a->offset[c], q->numframes);
				if (err) return fail ("seq %d bone %d ch %d: %s", i, b % h->numbones, c, err);
			}
		}
	}
	return NULL;
}

static const char *check_bodyparts (const studio_t *s, int numtex_refs)
{
	const studiohdr_t *h = STUDIO_HDR (s);
	const unsigned char *d = s->data;
	int size = s->size;
	const mstudiobodyparts_t *bp = (const mstudiobodyparts_t *)(d + h->bodypartindex);
	int i, j, k;

	for (i = 0; i < h->numbodyparts; i++, bp++)
	{
		const mstudiomodel_t *m;
		if (bp->nummodels < 0 || bp->nummodels > STUDIO_MAXMODELS) return fail ("bodypart %d: nummodels %d", i, bp->nummodels);
		if (bp->nummodels > 0 && (bp->base < 1 || bp->base > 1000000)) return fail ("bodypart %d: base %d", i, bp->base);
		if (!arr_ok (bp->modelindex, bp->nummodels, (int)sizeof(mstudiomodel_t), size, 4))
			return fail ("bodypart %d: bad model array", i);
		m = (const mstudiomodel_t *)(d + bp->modelindex);
		for (j = 0; j < bp->nummodels; j++, m++)
		{
			const mstudiomesh_t *me;
			const unsigned char *vb;
			if (m->nummesh < 0 || m->nummesh > STUDIO_MAXMESHES) return fail ("bodypart %d model %d: nummesh %d", i, j, m->nummesh);
			if (m->numverts < 0 || m->numverts > 32767) return fail ("model %d/%d: numverts %d", i, j, m->numverts);
			if (m->numnorms < 0 || m->numnorms > 32767) return fail ("model %d/%d: numnorms %d", i, j, m->numnorms);
			if (!arr_ok (m->meshindex, m->nummesh, (int)sizeof(mstudiomesh_t), size, 4)) return fail ("model %d/%d: bad meshes", i, j);
			if (!arr_ok (m->vertindex, m->numverts * 3, 4, size, 4)) return fail ("model %d/%d: bad verts", i, j);
			if (!arr_ok (m->normindex, m->numnorms * 3, 4, size, 4)) return fail ("model %d/%d: bad normals", i, j);
			if (!arr_ok (m->vertinfoindex, m->numverts, 1, size, 1)) return fail ("model %d/%d: bad vertinfo", i, j);
			if (!arr_ok (m->norminfoindex, m->numnorms, 1, size, 1)) return fail ("model %d/%d: bad norminfo", i, j);
			vb = d + m->vertinfoindex;
			for (k = 0; k < m->numverts; k++)
				if (vb[k] >= h->numbones) return fail ("model %d/%d: vert %d bone %d", i, j, k, vb[k]);
			vb = d + m->norminfoindex;
			for (k = 0; k < m->numnorms; k++)
				if (vb[k] >= h->numbones) return fail ("model %d/%d: norm %d bone %d", i, j, k, vb[k]);

			me = (const mstudiomesh_t *)(d + m->meshindex);
			for (k = 0; k < m->nummesh; k++, me++)
			{
				int pos = me->triindex;
				if (me->skinref < 0 || me->skinref >= h->numskinref) return fail ("model %d/%d mesh %d: skinref %d", i, j, k, me->skinref);
				if (pos < 0 || (pos & 1)) return fail ("model %d/%d mesh %d: tricmds misaligned", i, j, k);
				for (;;)
				{
					int n, cnt, v;
					const short *t;
					if (pos + 2 > size) return fail ("model %d/%d mesh %d: tricmds run off file", i, j, k);
					n = *(const short *)(d + pos);
					pos += 2;
					if (n == 0) break;
					cnt = n < 0 ? -n : n;
					if ((long long)pos + 8LL * cnt > size) return fail ("model %d/%d mesh %d: tricmds past end", i, j, k);
					t = (const short *)(d + pos);
					for (v = 0; v < cnt; v++, t += 4)
					{
						if (t[0] < 0 || t[0] >= m->numverts) return fail ("model %d/%d mesh %d: vert index %d", i, j, k, t[0]);
						if (t[1] < 0 || t[1] >= m->numnorms) return fail ("model %d/%d mesh %d: norm index %d", i, j, k, t[1]);
					}
					pos += 8 * cnt;
				}
			}
		}
	}
	(void)numtex_refs;
	return NULL;
}

const char *Studio_Validate (const studio_t *s)
{
	const studiohdr_t *h, *th;
	const unsigned char *texblob;
	int texsize, i, j;
	const char *err;

	if (!s || !s->data) return fail ("no model data");
	err = check_hdr (s->data, s->size, 1);
	if (err) return err;
	h = STUDIO_HDR (s);

	/* textures: in the main file, or in "<name>T.mdl" */
	if (Studio_NeedsTextureFile (s->data))
	{
		if (!s->tex) return fail ("texture file (<name>T.mdl) not loaded");
		err = check_hdr (s->tex, s->texsize, 0);
		if (err) return fail ("texture file: %s", err);
		texblob = s->tex; texsize = s->texsize;
	}
	else
	{
		texblob = s->data; texsize = s->size;
	}
	th = (const studiohdr_t *)texblob;
	if (th->numtextures < 1) return fail ("model has no textures");
	{
		const mstudiotexture_t *t = (const mstudiotexture_t *)(texblob + th->textureindex);
		for (i = 0; i < th->numtextures; i++, t++)
		{
			if (t->width < 1 || t->width > STUDIO_MAXTEXDIM || t->height < 1 || t->height > STUDIO_MAXTEXDIM)
				return fail ("texture %d: size %dx%d", i, t->width, t->height);
			if (t->index < 0 || (long long)t->index + (long long)t->width * t->height + 768 > texsize)
				return fail ("texture %d: pixel data outside file", i);
		}
	}

	/* skin families: every entry must name a texture */
	if (h->numskinref > 0 && h->numskinfamilies < 1) return fail ("skin refs without skin families");
	{
		const short *sk = (const short *)(s->data + h->skinindex);
		for (i = 0; i < h->numskinref * h->numskinfamilies; i++)
			if (sk[i] < 0 || sk[i] >= th->numtextures) return fail ("skin entry %d: texture %d", i, sk[i]);
	}

	{
		const mstudiobone_t *b = (const mstudiobone_t *)(s->data + h->boneindex);
		for (i = 0; i < h->numbones; i++, b++)
		{
			if (b->parent < -1 || b->parent >= i) return fail ("bone %d: parent %d", i, b->parent);
			for (j = 0; j < 6; j++)
				if (b->bonecontroller[j] < -1 || b->bonecontroller[j] >= h->numbonecontrollers)
					return fail ("bone %d: controller %d", i, b->bonecontroller[j]);
		}
	}
	{
		const mstudiobonecontroller_t *c = (const mstudiobonecontroller_t *)(s->data + h->bonecontrollerindex);
		for (i = 0; i < h->numbonecontrollers; i++, c++)
			if (c->bone < -1 || c->bone >= h->numbones) return fail ("controller %d: bone %d", i, c->bone);
	}
	{
		const mstudiobbox_t *x = (const mstudiobbox_t *)(s->data + h->hitboxindex);
		for (i = 0; i < h->numhitboxes; i++, x++)
			if (x->bone < 0 || x->bone >= h->numbones) return fail ("hitbox %d: bone %d", i, x->bone);
	}
	{
		const mstudioattachment_t *a = (const mstudioattachment_t *)(s->data + h->attachmentindex);
		for (i = 0; i < h->numattachments; i++, a++)
			if (a->bone < 0 || a->bone >= h->numbones) return fail ("attachment %d: bone %d", i, a->bone);
	}
	for (i = 1; i < h->numseqgroups; i++)
	{
		const studioseqhdr_t *sh = (const studioseqhdr_t *)s->seq[i];
		if (!sh) continue;		/* only an error if a sequence uses it (checked below) */
		if (s->seqsize[i] < (int)sizeof(studioseqhdr_t) || sh->id != IDSEQGRPHEADER || sh->version != STUDIO_VERSION)
			return fail ("sequence group %d: bad file", i);
	}

	err = check_bodyparts (s, h->numskinref);
	if (err) return err;
	return check_sequences (s);
}

/* ---- accessors ---- */
const mstudiobone_t *Studio_Bone (const studio_t *s, int i)
{ return (const mstudiobone_t *)(s->data + STUDIO_HDR(s)->boneindex) + i; }
const mstudioseqdesc_t *Studio_Seq (const studio_t *s, int i)
{ return (const mstudioseqdesc_t *)(s->data + STUDIO_HDR(s)->seqindex) + i; }
const mstudiobodyparts_t *Studio_BodyPart (const studio_t *s, int i)
{ return (const mstudiobodyparts_t *)(s->data + STUDIO_HDR(s)->bodypartindex) + i; }

const mstudiomodel_t *Studio_BodyModel (const studio_t *s, int bodypart, int body)
{
	const mstudiobodyparts_t *bp = Studio_BodyPart (s, bodypart);
	if (bp->nummodels < 1) return NULL;
	if (body < 0) body = 0;
	return (const mstudiomodel_t *)(s->data + bp->modelindex) + (body / bp->base) % bp->nummodels;
}
const mstudiomesh_t *Studio_Mesh (const studio_t *s, const mstudiomodel_t *m, int i)
{ return (const mstudiomesh_t *)(s->data + m->meshindex) + i; }
const short *Studio_MeshCmds (const studio_t *s, const mstudiomesh_t *m)
{ return (const short *)(s->data + m->triindex); }
const float *Studio_ModelVerts (const studio_t *s, const mstudiomodel_t *m)
{ return (const float *)(s->data + m->vertindex); }
const float *Studio_ModelNorms (const studio_t *s, const mstudiomodel_t *m)
{ return (const float *)(s->data + m->normindex); }
const unsigned char *Studio_ModelVertBones (const studio_t *s, const mstudiomodel_t *m)
{ return s->data + m->vertinfoindex; }

const mstudiotexture_t *Studio_Texture (const studio_t *s, int i)
{
	const studiohdr_t *th = STUDIO_TEXHDR (s);
	return (const mstudiotexture_t *)((const unsigned char *)th + th->textureindex) + i;
}
const unsigned char *Studio_TextureData (const studio_t *s, int i)
{ return (const unsigned char *)STUDIO_TEXHDR (s) + Studio_Texture (s, i)->index; }
const short *Studio_SkinRef (const studio_t *s, int family)
{
	const studiohdr_t *h = STUDIO_HDR (s);
	if (family < 0 || family >= h->numskinfamilies) family = 0;
	return (const short *)(s->data + h->skinindex) + family * h->numskinref;
}

const mstudioanim_t *Studio_SeqAnims (const studio_t *s, const mstudioseqdesc_t *q, int blend)
{
	const unsigned char *blob = q->seqgroup == 0 ? s->data : s->seq[q->seqgroup];
	if (blend < 0 || blend >= q->numblends) blend = 0;
	return (const mstudioanim_t *)(blob + q->animindex) + blend * STUDIO_HDR(s)->numbones;
}

short Studio_AnimValue (const mstudioanim_t *a, int ch, int frame)
{
	const mstudioanimvalue_t *v;
	int k = frame;
	if (!a->offset[ch]) return 0;
	v = (const mstudioanimvalue_t *)((const unsigned char *)a + a->offset[ch]);
	while (v->num.total <= k)
	{
		k -= v->num.total;
		v += v->num.valid + 1;
	}
	return v->num.valid > k ? v[k + 1].value : v[v->num.valid].value;
}

void Studio_BuildBoneTree (studio_t *s)
{
	studio_bonetree_t *t = &s->bones;
	int i, n = STUDIO_HDR (s)->numbones;

	memset (t, 0, sizeof(*t));
	t->numbones = n;
	t->firstroot = -1;
	for (i = 0; i < n; i++)
		t->firstchild[i] = t->nextsibling[i] = -1;
	for (i = n - 1; i >= 0; i--)		/* prepend, so lists come out in ascending order */
	{
		int p = Studio_Bone (s, i)->parent;
		t->parent[i] = (short)p;
		if (p < 0) { t->nextsibling[i] = (short)t->firstroot; t->firstroot = i; }
		else { t->nextsibling[i] = t->firstchild[p]; t->firstchild[p] = (short)i; }
	}
	for (i = 0; i < n; i++)				/* parent < i is guaranteed by Studio_Validate */
		t->depth[i] = t->parent[i] < 0 ? 0 : (unsigned char)(t->depth[t->parent[i]] + 1);
}

int Studio_BoneHasAncestor (const studio_bonetree_t *t, int bone, int ancestor)
{
	while (bone >= 0 && bone < t->numbones)
	{
		if (bone == ancestor) return 1;
		bone = t->parent[bone];
	}
	return 0;
}
