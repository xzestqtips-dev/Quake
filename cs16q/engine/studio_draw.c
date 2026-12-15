/* cs16q: studio model draw list. Turns a pose (bone matrices) into transformed, skinned, lit vertices
 * grouped into strip/fan batches. No engine or GL dependencies; gl_studio.c submits the result.
 * Relies on Studio_Validate: vertex, normal, bone and skinref indices are all range-checked there. */
#include <math.h>
#include <string.h>
#include "studio.h"

typedef struct {
	const studio_t *s;
	int body, skin;
	const float (*bones)[3][4];
	const studio_light_t *light;
	studio_vert_t *verts; int maxverts, nv;
	studio_batch_t *batches; int maxbatches, nb;
	int overflow;
} dctx_t;

static void walk_model (dctx_t *c, const mstudiomodel_t *m)
{
	const studio_t *s = c->s;
	const studiohdr_t *h = STUDIO_HDR (s), *th = STUDIO_TEXHDR (s);
	const float *vp = Studio_ModelVerts (s, m), *np = Studio_ModelNorms (s, m);
	const unsigned char *vb = Studio_ModelVertBones (s, m), *nb = s->data + m->norminfoindex;
	const short *skinref;
	int family = c->skin, i;

	if (family < 0 || family >= h->numskinfamilies) family = 0;
	skinref = Studio_SkinRef (s, family);

	for (i = 0; i < m->nummesh; i++)
	{
		const mstudiomesh_t *me = Studio_Mesh (s, m, i);
		const short *t = Studio_MeshCmds (s, me);
		int tex = skinref[me->skinref];
		const mstudiotexture_t *tx;
		float iw, ih;
		int flags;

		if (tex < 0 || tex >= th->numtextures) tex = 0;
		tx = Studio_Texture (s, tex);
		iw = 1.0f / (float)(tx->width > 0 ? tx->width : 1);
		ih = 1.0f / (float)(tx->height > 0 ? tx->height : 1);
		flags = tx->flags;

		for (;;)
		{
			int cnt = *t++, fan, k;
			if (!cnt) break;
			fan = cnt < 0;
			if (fan) cnt = -cnt;
			if (c->nb >= c->maxbatches || c->nv + cnt > c->maxverts) c->overflow = 1;
			if (c->verts && !c->overflow)
			{
				studio_batch_t *b = &c->batches[c->nb];
				b->texture = tex; b->flags = flags; b->fan = fan; b->first = c->nv; b->count = cnt;
			}
			for (k = 0; k < cnt; k++, t += 4)
			{
				if (c->verts && !c->overflow)
				{
					const float *v = vp + t[0] * 3, *n = np + t[1] * 3;
					const float (*mv)[4] = c->bones[vb[t[0]]], (*mn)[4] = c->bones[nb[t[1]]];
					studio_vert_t *o = &c->verts[c->nv + k];
					o->pos[0] = mv[0][0]*v[0] + mv[0][1]*v[1] + mv[0][2]*v[2] + mv[0][3];
					o->pos[1] = mv[1][0]*v[0] + mv[1][1]*v[1] + mv[1][2]*v[2] + mv[1][3];
					o->pos[2] = mv[2][0]*v[0] + mv[2][1]*v[1] + mv[2][2]*v[2] + mv[2][3];
					o->st[0] = (float)t[2] * iw;
					o->st[1] = (float)t[3] * ih;
					if (flags & STUDIO_NF_FULLBRIGHT)
						o->light = 1.0f;
					else
					{
						/* normals rotate with the bone (no translation, no scale: bones are rigid) */
						float nx = mn[0][0]*n[0] + mn[0][1]*n[1] + mn[0][2]*n[2];
						float ny = mn[1][0]*n[0] + mn[1][1]*n[1] + mn[1][2]*n[2];
						float nz = mn[2][0]*n[0] + mn[2][1]*n[1] + mn[2][2]*n[2];
						float d = nx * c->light->tolight[0] + ny * c->light->tolight[1] + nz * c->light->tolight[2];
						float l = c->light->ambient + (d > 0 ? d * c->light->shade : 0);
						o->light = l > 1.0f ? 1.0f : (l < 0 ? 0 : l);
					}
				}
			}
			if (c->verts && !c->overflow) c->nb++; else if (!c->verts) c->nb++;
			c->nv += cnt;
		}
	}
}

static void walk_body (dctx_t *c)
{
	const studiohdr_t *h = STUDIO_HDR (c->s);
	int i;
	for (i = 0; i < h->numbodyparts; i++)
	{
		const mstudiomodel_t *m = Studio_BodyModel (c->s, i, c->body);
		if (m) walk_model (c, m);
	}
}

int Studio_CountDraw (const studio_t *s, int body, int *numverts, int *numbatches)
{
	dctx_t c;
	memset (&c, 0, sizeof c);
	c.s = s; c.body = body;
	c.maxverts = c.maxbatches = 0x7fffffff;
	walk_body (&c);
	*numverts = c.nv; *numbatches = c.nb;
	return c.nb > 0;
}

int Studio_BuildDraw (const studio_t *s, int body, int skin, const float bones[STUDIO_MAXBONES][3][4],
	const studio_light_t *light, studio_vert_t *verts, int maxverts, studio_batch_t *batches, int maxbatches,
	int *numverts)
{
	dctx_t c;
	memset (&c, 0, sizeof c);
	c.s = s; c.body = body; c.skin = skin; c.bones = (const float (*)[3][4])bones; c.light = light;
	c.verts = verts; c.maxverts = maxverts; c.batches = batches; c.maxbatches = maxbatches;
	walk_body (&c);
	*numverts = c.nv;
	return c.overflow ? -1 : c.nb;
}
