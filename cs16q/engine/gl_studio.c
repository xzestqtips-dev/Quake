/* cs16q: engine side of the GoldSrc studio model ("MDL", IDST v10) loader.
 * Parsing and validation live in studio.c (no engine dependencies). This file finds the extra
 * files (<name>T.mdl textures, <name>NN.mdl sequence groups), uploads the textures to GL and
 * fills in the model_t, and draws it (R_DrawStudioModel; the pose and vertex math are in
 * studio.c/studio_pose.c/studio_draw.c, the animation state machine in studio_anim.c).
 * Files come through the normal Quake search path, so loose files under <gamedir>/models/ work. */
#include "quakedef.h"
#include "studio.h"
#include "studio_anim.h"

void Mod_LoadStudioModel (model_t *mod, void *buffer);
void Studio_Init (void);

static int studio_loads;		/* bumped on every model load: per-entity animation state is rebuilt after it */

/* ---- extra files ---- */

static byte *Studio_LoadExtra (char *name, int *size)
{
	FILE	*f;
	int		len;
	byte	*buf;

	len = COM_FOpenFile (name, &f);
	if (!f)
		return NULL;
	if (len <= 0)
	{
		fclose (f);
		return NULL;
	}
	buf = Hunk_AllocName (len, "studio");
	if (fread (buf, 1, len, f) != (size_t)len)
	{
		fclose (f);
		Sys_Error ("Studio: short read on %s", name);
	}
	fclose (f);
	*size = len;
	return buf;
}

/* ---- textures ---- */

/* Studio textures carry their own 256-color palette, so they cannot go through GL_LoadTexture
 * (which uses the global Quake palette). Uploaded textures are remembered by name so reloading the
 * model on every map change reuses the same GL texture instead of leaking a new one. */
#define STUDIO_TEXCACHE 512
static struct {
	char			id[MAX_QPATH + 12];
	int				w, h;
	unsigned int	crc;
	int				texnum;
} stex[STUDIO_TEXCACHE];
static int numstex;

static int Studio_UploadTexture (const studio_t *s, int i, char *modelname)
{
	const mstudiotexture_t	*t = Studio_Texture (s, i);
	const byte	*pix = Studio_TextureData (s, i);
	const byte	*pal = pix + t->width * t->height;
	char		id[MAX_QPATH + 12];
	unsigned int crc;
	int			slot, n, texnum, w = t->width, h = t->height, pw, ph, x, y, level;
	int			masked = (t->flags & STUDIO_NF_MASKED) != 0;
	byte		*rgba;

	sprintf (id, "%.*s#%d", MAX_QPATH - 1, modelname, i);
	crc = 2166136261u ^ (unsigned)t->flags;		/* FNV-1a over pixels + palette */
	for (n = 0; n < w * h + 768; n++)
		crc = (crc ^ pix[n]) * 16777619u;

	for (slot = 0; slot < numstex; slot++)
		if (!strcmp (stex[slot].id, id))
			break;
	if (slot < numstex && stex[slot].w == w && stex[slot].h == h && stex[slot].crc == crc)
		return stex[slot].texnum;			/* already on the GPU */
	if (slot == numstex && numstex < STUDIO_TEXCACHE)
	{
		strcpy (stex[slot].id, id);
		stex[slot].texnum = texture_extension_number++;
		numstex++;
	}
	if (slot < numstex)
		texnum = stex[slot].texnum;
	else
		texnum = texture_extension_number++;	/* cache full: leaks, but still works */

	/* scale up to power-of-two sizes (nearest), capped at gl_max_size */
	for (pw = 1; pw < w; pw <<= 1) ;
	for (ph = 1; ph < h; ph <<= 1) ;
	while (pw > 1 && pw > (int)gl_max_size.value) pw >>= 1;
	while (ph > 1 && ph > (int)gl_max_size.value) ph >>= 1;

	rgba = malloc (pw * ph * 4);
	if (!rgba)
		Sys_Error ("Studio: out of memory for %s", id);
	for (y = 0; y < ph; y++)
		for (x = 0; x < pw; x++)
		{
			int idx = pix[(y * h / ph) * w + (x * w / pw)];
			byte *o = rgba + (y * pw + x) * 4;
			if (masked && idx == 255)
			{
				o[0] = o[1] = o[2] = o[3] = 0;		/* black, so filtering does not bleed the key color */
				continue;
			}
			o[0] = pal[idx * 3]; o[1] = pal[idx * 3 + 1]; o[2] = pal[idx * 3 + 2]; o[3] = 255;
		}

	GL_Bind (texnum);
	glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	/* box-filtered mip chain, in place (writes never overtake reads) */
	level = 0;
	while (pw > 1 || ph > 1)
	{
		int nw = pw > 1 ? pw >> 1 : 1, nh = ph > 1 ? ph >> 1 : 1, c;
		for (y = 0; y < nh; y++)
			for (x = 0; x < nw; x++)
			{
				int x0 = pw > 1 ? x * 2 : 0, y0 = ph > 1 ? y * 2 : 0;
				int x1 = pw > 1 ? x0 + 1 : 0, y1 = ph > 1 ? y0 + 1 : 0;
				byte *o = rgba + (y * nw + x) * 4;
				const byte *a = rgba + (y0 * pw + x0) * 4, *b = rgba + (y0 * pw + x1) * 4;
				const byte *cc = rgba + (y1 * pw + x0) * 4, *d = rgba + (y1 * pw + x1) * 4;
				for (c = 0; c < 4; c++)
					o[c] = (a[c] + b[c] + cc[c] + d[c]) >> 2;
			}
		pw = nw; ph = nh;
		level++;
		glTexImage2D (GL_TEXTURE_2D, level, GL_RGBA, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	}
	free (rgba);
	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	if (slot < numstex)
	{
		stex[slot].w = t->width; stex[slot].h = t->height; stex[slot].crc = crc;
	}
	return texnum;
}

/* ---- model ---- */

void Mod_LoadStudioModel (model_t *mod, void *buffer)
{
	int				size = com_filesize;		/* still the size of the file Mod_LoadModel just read */
	studio_t		*s;
	byte			*data;
	const studiohdr_t *h, *th;
	const char		*err;
	char			base[MAX_QPATH], fn[MAX_QPATH + 8];
	char			*dot;
	int				i, g;
	float			r;

	if (size < (int)sizeof(studiohdr_t))
		Sys_Error ("%s: not a studio model", mod->name);
	studio_loads++;

	s = Hunk_AllocName (sizeof(studio_t), "studio");
	memset (s, 0, sizeof(*s));
	data = Hunk_AllocName (size, "studio");
	memcpy (data, buffer, size);				/* buffer is temporary hunk; keep our own copy */
	s->data = data;
	s->size = size;
	s->seq[0] = data;
	s->seqsize[0] = size;

	err = Studio_CheckHeader (data, size);
	if (err)
		Sys_Error ("%s: %s", mod->name, err);
	h = STUDIO_HDR (s);

	strncpy (base, mod->name, sizeof(base) - 1);
	base[sizeof(base) - 1] = 0;
	dot = strrchr (base, '.');
	if (dot && !strchr (dot, '/'))
		*dot = 0;
	if (strlen (base) > MAX_QPATH - 8)
		Sys_Error ("%s: path too long", mod->name);

	if (Studio_NeedsTextureFile (data))
	{
		sprintf (fn, "%sT.mdl", base);
		s->tex = Studio_LoadExtra (fn, &s->texsize);
		if (!s->tex)
			Sys_Error ("%s: needs %s (not found)", mod->name, fn);
	}
	for (i = 0; i < h->numseq; i++)				/* only the groups a sequence actually uses */
	{
		g = Studio_Seq (s, i)->seqgroup;
		if (g > 0 && g < h->numseqgroups && g < STUDIO_MAXSEQGROUPS && !s->seq[g])
		{
			sprintf (fn, "%s%02d.mdl", base, g);
			s->seq[g] = Studio_LoadExtra (fn, &s->seqsize[g]);
			if (!s->seq[g])
				Sys_Error ("%s: needs %s (not found)", mod->name, fn);
		}
	}

	err = Studio_Validate (s);
	if (err)
		Sys_Error ("%s: %s", mod->name, err);

	Studio_BuildBoneTree (s);

	th = STUDIO_TEXHDR (s);
	for (i = 0; i < th->numtextures; i++)
		s->gltex[i] = Studio_UploadTexture (s, i, mod->name);

	mod->type = mod_studio;
	mod->studio = s;
	mod->numframes = h->numseq;
	mod->synctype = ST_SYNC;
	mod->flags = 0;
	for (i = 0; i < 3; i++)
	{
		mod->mins[i] = h->min[i];
		mod->maxs[i] = h->max[i];
	}
	if (mod->mins[0] == 0 && mod->mins[1] == 0 && mod->mins[2] == 0 &&
	    mod->maxs[0] == 0 && mod->maxs[1] == 0 && mod->maxs[2] == 0)
		for (i = 0; i < 3; i++)
		{
			mod->mins[i] = h->bbmin[i];
			mod->maxs[i] = h->bbmax[i];
		}
	if (mod->mins[0] == 0 && mod->mins[1] == 0 && mod->mins[2] == 0 &&
	    mod->maxs[0] == 0 && mod->maxs[1] == 0 && mod->maxs[2] == 0)
		for (i = 0; i < 3; i++)
		{
			mod->mins[i] = -16;
			mod->maxs[i] = 16;
		}
	mod->radius = 0;
	for (i = 0; i < 3; i++)
	{
		r = fabs (mod->mins[i]) > fabs (mod->maxs[i]) ? fabs (mod->mins[i]) : fabs (mod->maxs[i]);
		mod->radius += r * r;
	}
	mod->radius = sqrt (mod->radius);
}

/* ---- drawing ---- */

void R_RotateForEntity (entity_t *e);
int R_LightPoint (vec3_t p);
void R_DrawStudioModel (entity_t *e);
void R_StudioRestart (entity_t *e);
void R_StudioTrigger (entity_t *e, int trig);

/* One animation state machine per entity slot (cl_entities index, plus one extra slot for cl.viewent),
 * created the first time the entity is drawn. The game still picks sequences through e->frame (QuakeC
 * weaponframe): when it changes, that sequence is played as the state it belongs to (a shot, a reload,
 * ...), which then returns to idle by itself and crossfades. Inputs can also come in without touching
 * e->frame: R_StudioTrigger and the studio_draw/fire/reload/holster commands. */
#define STUDIO_SLOTS (MAX_EDICTS + 1)
static studio_anim_t	*anims[STUDIO_SLOTS];
static int				anim_gen[STUDIO_SLOTS];
static int				reqframe[STUDIO_SLOTS];		/* last e->frame the game asked for */

static cvar_t	studio_crossfade = {"studio_crossfade", "1"};	/* multiplies crossfade times; 0 = hard cuts */
/* 1: the view model's e->frame (weaponframe) is a code from sv_wpn.c: bit 7 silencer on, bits 6..3 event counter, bits 2..0 the event:
 * 0 draw, 1 fire, 2 reload, 3 shotgun finish, 4 silencer on, 5 silencer off, 6 shotgun start, 7 shell in.
 * 0: it is a sequence number, as in QuakeC. */
static cvar_t	studio_wpnproto = {"studio_wpnproto", "1"};

static int Studio_Slot (entity_t *e)
{
	if (e == &cl.viewent)
		return MAX_EDICTS;
	if (e >= cl_entities && e < cl_entities + MAX_EDICTS)
		return (int)(e - cl_entities);
	return -1;
}

static float	flash_until;		/* view model muzzle flash glow (gl_csfx.c) shows until this client time */
static int		flash_att;			/* attachment of the muzzle */

/* model events: 5004 plays a sound, 5001 is the muzzle flash light. Others are ignored for now. */
static void Studio_OnEvent (void *user, int event, const char *options)
{
	entity_t	*e = user;
	int			ent = (e == &cl.viewent) ? cl.viewentity : (int)(e - cl_entities);
	entity_t	*src = (e == &cl.viewent) ? &cl_entities[cl.viewentity] : e;

	switch (event)
	{
	case 5004:
		{
			char	name[MAX_QPATH];
			sfx_t	*sfx;
			int		n = 0;

			while (options[n] == ' ') n++;
			strncpy (name, options + n, sizeof(name) - 1);
			name[sizeof(name) - 1] = 0;
			if (!name[0])
				break;
			sfx = S_PrecacheSound (name);
			if (sfx)
				S_StartSound (ent, 1 /* CHAN_WEAPON */, sfx, src->origin, 1.0f, 1.0f);
		}
		break;
	case 5001:
		if (e == &cl.viewent)
		{
			int	k = 0;

			while (options[k] == ' ') k++;
			flash_att = (options[k] >= '0' && options[k] <= '9') ? options[k] - '0' : 0;
			flash_until = cl.time + 0.06f;
		}
		{
			dlight_t	*dl = CL_AllocDlight (ent);
			vec3_t		fv, rv, uv;

			VectorCopy (src->origin, dl->origin);
			dl->origin[2] += 16;
			AngleVectors (src->angles, fv, rv, uv);
			VectorMA (dl->origin, 18, fv, dl->origin);
			dl->radius = 200 + (rand () & 31);
			dl->minlight = 32;
			dl->die = cl.time + 0.1;
		}
		break;
	}
}

static studio_anim_t *Studio_GetAnim (entity_t *e, int slot)
{
	studio_anim_t	*a = anims[slot];
	const studio_t	*s = e->model->studio;

	if (a && a->s == s && anim_gen[slot] == studio_loads)
		return a;
	if (!a)
	{
		a = malloc (sizeof(*a));
		if (!a)
			return NULL;
		anims[slot] = a;
	}
	Studio_AnimInit (a, s);
	Studio_AnimSetEventHandler (a, Studio_OnEvent, e);
	Studio_AnimSetSeed (a, (unsigned int)rand () * 2654435761u + (unsigned int)slot);
	anim_gen[slot] = studio_loads;
	reqframe[slot] = -1;
	return a;
}

static studio_anim_t *Studio_AnimFor (entity_t *e)
{
	int slot;
	if (!e->model || e->model->type != mod_studio || !e->model->studio)
		return NULL;
	slot = Studio_Slot (e);
	return slot >= 0 ? Studio_GetAnim (e, slot) : NULL;
}

void R_StudioRestart (entity_t *e)
{
	studio_anim_t *a = Studio_AnimFor (e);
	if (a)
		Studio_AnimRestart (a, cl.time);
}

/* the event of a view model frame code (bits 2..0, see studio_wpnproto): the right trigger or named sequence */
static void Studio_WpnEvent (studio_anim_t *a, int code)
{
	switch (code)
	{
	case 0: case 1: case 2:
		Studio_AnimTrigger (a, (studio_trigger_t)code, cl.time);
		break;
	case 3:
		Studio_AnimPlayRole (a, SROLE_SHELL_END, cl.time);
		break;
	case 4:
		Studio_AnimPlayRole (a, SROLE_ATTACH, cl.time);
		break;
	case 5:
		Studio_AnimPlayRole (a, SROLE_DETACH, cl.time);
		break;
	case 6:
		/* a model without the shotgun sequences still shows its plain reload */
		if (Studio_AnimPlayRole (a, SROLE_SHELL_START, cl.time) == STRIG_REJECTED)
			Studio_AnimTrigger (a, STRIG_RELOAD, cl.time);
		break;
	case 7:
		Studio_AnimPlayRole (a, SROLE_SHELL_INSERT, cl.time);
		break;
	default:
		break;
	}
}

/* trig: 0 draw, 1 fire, 2 reload, 3 holster (studio_trigger_t) */
void R_StudioTrigger (entity_t *e, int trig)
{
	studio_anim_t *a = Studio_AnimFor (e);
	if (a)
		Studio_AnimTrigger (a, (studio_trigger_t)trig, cl.time);
}

static studio_vert_t	*dverts;		static int maxdverts;
static studio_batch_t	*dbatches;	static int maxdbatches;

void R_DrawStudioModel (entity_t *e)
{
	const studio_t	*s;
	static float	bones[STUDIO_MAXBONES][3][4];
	studio_anim_t	*a;
	studio_light_t	light;
	vec3_t			ang, fwd, right, up;
	static const float wl[3] = {0.28f, 0.19f, 0.94f};	/* world light direction (toward the light) */
	float			base;
	int				seq, slot, nv, nb, got, i, lastbound = -1, masked = 0;

	if (!e->model || e->model->type != mod_studio || !e->model->studio)
		return;
	s = e->model->studio;
	if (STUDIO_HDR (s)->numseq < 1)
		return;

	seq = e->frame;
	if (seq < 0 || seq >= STUDIO_HDR (s)->numseq)
		seq = 0;

	slot = Studio_Slot (e);
	a = slot >= 0 ? Studio_GetAnim (e, slot) : NULL;
	if (a)
	{
		a->fade_scale = studio_crossfade.value > 0 ? studio_crossfade.value : 0;
		if (e == &cl.viewent && studio_wpnproto.value)
		{
			int code = (int)e->frame & 127;				/* without the silencer bit */

			Studio_AnimSetUnsil (a, !((int)e->frame & 128));	/* before the event: it may pick the sequence */
			if (reqframe[slot] < 0)						/* new model on the view entity: take it out */
			{
				reqframe[slot] = code;
				Studio_AnimTrigger (a, STRIG_DRAW, cl.time);
				if (a->state == SA_NONE)				/* no draw sequence: just idle */
					Studio_AnimPlaySeq (a, a->set.idle >= 0 ? a->set.idle : 0, cl.time);
			}
			else if (reqframe[slot] != code)			/* the counter moved: a new event */
			{
				reqframe[slot] = code;
				Studio_WpnEvent (a, code & 7);
			}
		}
		else if (a->state == SA_NONE || reqframe[slot] != e->frame)
		{
			reqframe[slot] = e->frame;
			Studio_AnimPlaySeq (a, seq, cl.time);		/* the game picked a sequence */
		}
		if (Studio_AnimHidden (a))						/* holstered: nothing to see */
			return;
		Studio_AnimMatrices (a, cl.time, bones);
	}
	else
	{
		static const unsigned char ctl[4] = {127, 127, 127, 127};
		static const unsigned char blend[2] = {0, 0};
		Studio_SetupBones (s, seq, 0.0f, blend, ctl, 0, bones);	/* not an entity we can keep state for: first frame */
	}

	/* light: one brightness from the map at the entity, plus a fixed directional term */
	base = R_LightPoint (e->origin) / 192.0f;
	if (base > 1) base = 1;
	if (base < 0.2f) base = 0.2f;
	light.ambient = 0.55f * base;
	light.shade = 0.45f * base;
	ang[0] = -e->angles[0]; ang[1] = e->angles[1]; ang[2] = e->angles[2];	/* same pitch flip as R_RotateForEntity */
	AngleVectors (ang, fwd, right, up);
	light.tolight[0] = wl[0] * fwd[0] + wl[1] * fwd[1] + wl[2] * fwd[2];
	light.tolight[1] = -(wl[0] * right[0] + wl[1] * right[1] + wl[2] * right[2]);	/* model +y is left */
	light.tolight[2] = wl[0] * up[0] + wl[1] * up[1] + wl[2] * up[2];

	if (!Studio_CountDraw (s, 0, &nv, &nb))
		return;
	if (nv > maxdverts)
	{
		free (dverts);
		maxdverts = nv + 256;
		dverts = malloc (maxdverts * sizeof(*dverts));
		if (!dverts) { maxdverts = 0; return; }
	}
	if (nb > maxdbatches)
	{
		free (dbatches);
		maxdbatches = nb + 64;
		dbatches = malloc (maxdbatches * sizeof(*dbatches));
		if (!dbatches) { maxdbatches = 0; return; }
	}
	got = Studio_BuildDraw (s, 0, e->skinnum, bones, &light, dverts, maxdverts, dbatches, maxdbatches, &nv);
	if (got < 0)
		return;

	glPushMatrix ();
	R_RotateForEntity (e);
	glShadeModel (GL_SMOOTH);
	glTexEnvf (GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

	for (i = 0; i < got; i++)
	{
		const studio_batch_t *b = &dbatches[i];
		int k, m = (b->flags & STUDIO_NF_MASKED) != 0;

		if (b->texture != lastbound)
		{
			GL_Bind (s->gltex[b->texture]);
			lastbound = b->texture;
		}
		if (m != masked)
		{
			if (m) { glEnable (GL_ALPHA_TEST); glAlphaFunc (GL_GREATER, 0.5f); }
			else glDisable (GL_ALPHA_TEST);
			masked = m;
		}
		glBegin (b->fan ? GL_TRIANGLE_FAN : GL_TRIANGLE_STRIP);
		for (k = 0; k < b->count; k++)
		{
			const studio_vert_t *v = &dverts[b->first + k];
			glColor3f (v->light, v->light, v->light);
			glTexCoord2f (v->st[0], v->st[1]);
			glVertex3fv (v->pos);
		}
		glEnd ();
	}

	if (masked)
		glDisable (GL_ALPHA_TEST);
	glColor3f (1, 1, 1);
	glTexEnvf (GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
	glShadeModel (GL_FLAT);
	glPopMatrix ();

	/* muzzle flash glow at the model's muzzle attachment, in world space */
	if (e == &cl.viewent && cl.time < flash_until)
	{
		const studiohdr_t			*h = STUDIO_HDR (s);
		const mstudioattachment_t	*at;
		vec3_t						p, wp;

		VectorCopy (vec3_origin, p);
		p[0] = 20;									/* no attachment: in front of the gun */
		if (flash_att < h->numattachments)
		{
			at = (const mstudioattachment_t *)(s->data + h->attachmentindex) + flash_att;
			if (at->bone >= 0 && at->bone < h->numbones)
				for (i = 0; i < 3; i++)
					p[i] = bones[at->bone][i][0] * at->org[0] + bones[at->bone][i][1] * at->org[1]
						+ bones[at->bone][i][2] * at->org[2] + bones[at->bone][i][3];
		}
		for (i = 0; i < 3; i++)					/* model x forward, y left, z up */
			wp[i] = e->origin[i] + fwd[i] * p[0] - right[i] * p[1] + up[i] * p[2];
		CSFX_DrawFlash (wp, 6.0f + (float)(rand () & 3));
	}
}

/* studio_info <models/x.mdl>: load a model and print what is in it */
static void Studio_Info_f (void)
{
	model_t				*m;
	const studio_t		*s;
	const studiohdr_t	*h, *th;
	int					i, j, k, tris = 0;

	if (Cmd_Argc () != 2)
	{
		Con_Printf ("studio_info <models/name.mdl>\n");
		return;
	}
	m = Mod_ForName (Cmd_Argv (1), false);
	if (!m)
	{
		Con_Printf ("%s: not found\n", Cmd_Argv (1));
		return;
	}
	if (m->type != mod_studio || !m->studio)
	{
		Con_Printf ("%s: not a studio model\n", m->name);
		return;
	}
	s = m->studio;
	h = STUDIO_HDR (s);
	th = STUDIO_TEXHDR (s);
	for (i = 0; i < h->numbodyparts; i++)
		for (j = 0; j < Studio_BodyPart (s, i)->nummodels; j++)
		{
			const mstudiomodel_t *md = Studio_BodyModel (s, i, j * Studio_BodyPart (s, i)->base);
			for (k = 0; k < md->nummesh; k++)
				tris += Studio_Mesh (s, md, k)->numtris;
		}
	for (i = 0; i < h->numbones; i++)
		Con_Printf ("  bone %d %-16.16s parent %d depth %d\n", i, Studio_Bone (s, i)->name, s->bones.parent[i], s->bones.depth[i]);
	Con_Printf ("%s: %d bytes, %d bones, %d hitboxes, %d attachments, %d tris\n",
		m->name, s->size, h->numbones, h->numhitboxes, h->numattachments, tris);
	Con_Printf ("%d body parts, %d skin families, %d textures%s\n",
		h->numbodyparts, h->numskinfamilies, th->numtextures, s->tex ? " (T file)" : "");
	for (i = 0; i < th->numtextures; i++)
		Con_Printf ("  tex %d: %s %dx%d%s\n", i, Studio_Texture (s, i)->name,
			Studio_Texture (s, i)->width, Studio_Texture (s, i)->height,
			(Studio_Texture (s, i)->flags & STUDIO_NF_MASKED) ? " masked" : "");
	Con_Printf ("%d sequences, %d sequence groups\n", h->numseq, h->numseqgroups);
	for (i = 0; i < h->numseq && i < 40; i++)
	{
		const mstudioseqdesc_t *q = Studio_Seq (s, i);
		Con_Printf ("  %2d %-24.24s %3d frames @ %.0f fps%s\n", i, q->label, q->numframes, q->fps,
			(q->flags & 1) ? " loop" : "");
	}
	if (h->numseq > 40)
		Con_Printf ("  ... %d more\n", h->numseq - 40);
}

/* studio_draw / studio_fire / studio_reload / studio_holster: drive the view model's state machine by
 * hand (the game normally does it through the weapon frame). studio_state prints where it is. */
static void Studio_Trigger_f (void)
{
	static const char *const names[STRIG_NUM] = {"studio_draw", "studio_fire", "studio_reload", "studio_holster"};
	static const char *const results[3] = {"rejected", "ok", "deferred"};
	studio_anim_t *a = Studio_AnimFor (&cl.viewent);
	int t;

	if (!a)
	{
		Con_Printf ("no studio view model\n");
		return;
	}
	for (t = 0; t < STRIG_NUM; t++)
		if (!strcmp (Cmd_Argv (0), names[t]))
			break;
	if (t < STRIG_NUM)
		Con_Printf ("%s: %s\n", names[t], results[Studio_AnimTrigger (a, (studio_trigger_t)t, cl.time)]);
}

static void Studio_State_f (void)
{
	studio_anim_t *a = Studio_AnimFor (&cl.viewent);
	if (!a)
	{
		Con_Printf ("no studio view model\n");
		return;
	}
	Studio_AnimUpdate (a, cl.time);
	Con_Printf ("state %s, seq %d (%s), frame %.1f%s\n", Studio_AnimStateName (a->state), a->seq,
		Studio_Seq (a->s, a->seq)->label, Studio_AnimFrame (a, cl.time), a->fading ? ", crossfading" : "");
	Con_Printf ("idle %d draw %d reload %d holster %d, %d fire:", a->set.idle, a->set.draw, a->set.reload,
		a->set.holster, a->set.numfire);
	{
		int i;
		for (i = 0; i < a->set.numfire; i++)
			Con_Printf (" %d", a->set.fire[i]);
	}
	Con_Printf ("\n");
}

void Studio_Init (void)
{
	Cvar_RegisterVariable (&studio_crossfade);
	Cvar_RegisterVariable (&studio_wpnproto);
	Cmd_AddCommand ("studio_info", Studio_Info_f);
	Cmd_AddCommand ("studio_draw", Studio_Trigger_f);
	Cmd_AddCommand ("studio_fire", Studio_Trigger_f);
	Cmd_AddCommand ("studio_reload", Studio_Trigger_f);
	Cmd_AddCommand ("studio_holster", Studio_Trigger_f);
	Cmd_AddCommand ("studio_state", Studio_State_f);
}
