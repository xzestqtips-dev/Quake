/* cs16q: tests for engine/studio.c. Builds synthetic IDST models (embedded and split-file variants),
 * checks they validate, walks every table through the accessors, then mutates/truncates them at
 * random: whatever Studio_Validate accepts must be walkable with no out-of-bounds access.
 *   gcc -std=gnu89 -g -fsanitize=address,undefined -I../engine ../engine/studio.c ../engine/studio_pose.c ../engine/studio_anim.c ../engine/studio_draw.c studio_test.c -lm -o studio_test
 *   ./studio_test [iterations] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "studio.h"
#include "studio_anim.h"

#define BUFSZ 16384
typedef struct { unsigned char b[BUFSZ]; int n; } blob_t;

static int put (blob_t *o, const void *src, int len)	/* append, 4-byte aligned; returns offset */
{
	int off = (o->n + 3) & ~3;
	if (off + len > BUFSZ) { fprintf (stderr, "test blob overflow\n"); exit (2); }
	memset (o->b + o->n, 0, off - o->n);
	if (src) memcpy (o->b + off, src, len); else memset (o->b + off, 0, len);
	o->n = off + len;
	return off;
}

static void build (blob_t *main, blob_t *tex, blob_t *grp, int split)
{
	studiohdr_t h; mstudiobone_t bn[2]; mstudiobonecontroller_t ctl; mstudiobbox_t hb;
	mstudioseqgroup_t sg; mstudioevent_t ev; mstudioattachment_t at;
	mstudiotexture_t tx; mstudiobodyparts_t bp; mstudiomodel_t md; mstudiomesh_t me;
	unsigned char pix[8*8+768]; short skin[1]; float verts[9] = {0,0,0, 10,0,0, 0,10,0}, norm[3] = {0,0,1};
	unsigned char vinfo[3] = {0,1,1}, ninfo[1] = {0}; short cmds[1+4*3+1];
	mstudioanim_t anim[2]; unsigned short runs[16]; int i, animoff, runoff;
	blob_t *an = split ? grp : main;
	int hdroff;

	memset (main, 0, sizeof(*main)); memset (tex, 0, sizeof(*tex)); memset (grp, 0, sizeof(*grp));
	memset (&h, 0, sizeof h);
	h.id = IDSTUDIOHEADER; h.version = STUDIO_VERSION; strcpy (h.name, "test.mdl");
	hdroff = put (main, &h, sizeof h);			/* patched at the end */

	/* animation data (in main file, or in the "01" sequence group file) */
	if (split) { studioseqhdr_t sh; memset (&sh, 0, sizeof sh); sh.id = IDSEQGRPHEADER; sh.version = STUDIO_VERSION; put (grp, &sh, sizeof sh); }
	memset (anim, 0, sizeof anim); memset (runs, 0, sizeof runs);
	/* bone 1 rot channel 3: run1 valid 2 total 2, run2 valid 1 total 1 (3 frames) */
	runs[0] = 2 | (2 << 8); runs[1] = 100; runs[2] = 200; runs[3] = 1 | (1 << 8); runs[4] = 300;
	animoff = put (an, anim, sizeof anim);
	runoff = put (an, runs, sizeof runs);
	((mstudioanim_t *)(an->b + animoff))[1].offset[3] = (unsigned short)(runoff - (animoff + sizeof(mstudioanim_t)));

	/* tables */
	memset (bn, 0, sizeof bn);
	bn[0].value[0] = 5.0f; bn[1].scale[3] = 0.001f;
	strcpy (bn[0].name, "root"); bn[0].parent = -1; for (i = 0; i < 6; i++) bn[0].bonecontroller[i] = bn[1].bonecontroller[i] = -1;
	strcpy (bn[1].name, "child"); bn[1].parent = 0; bn[1].bonecontroller[0] = 0;
	h.numbones = 2; h.boneindex = put (main, bn, sizeof bn);
	memset (&ctl, 0, sizeof ctl); ctl.bone = 1; ctl.type = 1; ctl.start = 0; ctl.end = 10; ctl.index = 0;
	h.numbonecontrollers = 1; h.bonecontrollerindex = put (main, &ctl, sizeof ctl);
	memset (&hb, 0, sizeof hb); hb.bone = 1;
	h.numhitboxes = 1; h.hitboxindex = put (main, &hb, sizeof hb);
	memset (&sg, 0, sizeof sg); strcpy (sg.label, "default");
	h.numseqgroups = split ? 2 : 1;
	{ mstudioseqgroup_t sgs[2]; memset (sgs, 0, sizeof sgs); h.seqgroupindex = put (main, sgs, sizeof(sgs[0]) * h.numseqgroups); }
	/* sequences, all 3 frames at 10 fps (0.2 s) sharing one animation: the state machine tests need the
	 * labels (idle, draw, two shots, reload, holster) and a few events, not different motion */
	{
		static const struct { const char *label; int ev_frame, ev_code; const char *ev_opt; } defs[15] = {
			{"idle", 1, 5001, ""}, {"draw", 2, 7002, ""}, {"shoot1", 0, 7001, "flash"},
			{"shoot2", 0, 7001, "flash"}, {"reload", 1, 7004, "snd.wav"}, {"holster", -1, 0, ""},
			/* 6.. : unsilenced variants (no reload_unsil on purpose), silencer and shotgun sequences */
			{"idle_unsil", 1, 7010, ""}, {"shoot1_unsil", 0, 7011, ""}, {"draw_unsil", 2, 7012, ""},
			{"add_silencer", 1, 7020, ""}, {"detach_silencer", 1, 7021, ""},
			{"start_reload", 1, 7030, ""}, {"insert", 1, 7031, ""}, {"after_reload", 1, 7032, ""},
			{"shoot_unsil_empty", -1, 0, ""}};
		mstudioseqdesc_t qs[15]; int k;
		memset (qs, 0, sizeof qs);
		for (k = 0; k < 15; k++)
		{
			memset (&ev, 0, sizeof ev);
			ev.frame = defs[k].ev_frame; ev.event = defs[k].ev_code; strcpy (ev.options, defs[k].ev_opt);
			strcpy (qs[k].label, defs[k].label); qs[k].fps = 10; qs[k].numframes = 3; qs[k].numblends = 1;
			if (defs[k].ev_frame >= 0) { qs[k].numevents = 1; qs[k].eventindex = put (main, &ev, sizeof ev); }
			qs[k].animindex = animoff; qs[k].seqgroup = split ? 1 : 0;
		}
		h.numseq = 15; h.seqindex = put (main, qs, sizeof qs);
	}

	memset (&at, 0, sizeof at); at.bone = 1;
	h.numattachments = 1; h.attachmentindex = put (main, &at, sizeof at);

	for (i = 0; i < 64; i++) pix[i] = (unsigned char)(i * 4);
	for (i = 0; i < 768; i++) pix[64 + i] = (unsigned char)i;
	memset (&tx, 0, sizeof tx); strcpy (tx.name, "skin.bmp"); tx.width = 8; tx.height = 8; tx.flags = STUDIO_NF_MASKED;
	if (split)
	{
		studiohdr_t th; memset (&th, 0, sizeof th); th.id = IDSTUDIOHEADER; th.version = STUDIO_VERSION;
		put (tex, &th, sizeof th);
		tx.index = put (tex, pix, sizeof pix);
		th.numtextures = 1; th.textureindex = put (tex, &tx, sizeof tx);
		memcpy (tex->b, &th, sizeof th);
	}
	else
	{
		tx.index = put (main, pix, sizeof pix);
		h.numtextures = 1; h.textureindex = put (main, &tx, sizeof tx);
	}
	skin[0] = 0; h.numskinref = 1; h.numskinfamilies = 1; h.skinindex = put (main, skin, sizeof skin);

	memset (&md, 0, sizeof md); strcpy (md.name, "body");
	md.numverts = 3; md.vertindex = put (main, verts, sizeof verts); md.vertinfoindex = put (main, vinfo, sizeof vinfo);
	md.numnorms = 1; md.normindex = put (main, norm, sizeof norm); md.norminfoindex = put (main, ninfo, sizeof ninfo);
	cmds[0] = 3; for (i = 0; i < 3; i++) { cmds[1+i*4] = (short)i; cmds[2+i*4] = 0; cmds[3+i*4] = 1; cmds[4+i*4] = 1; } cmds[13] = 0;
	memset (&me, 0, sizeof me); me.numtris = 1; me.triindex = put (main, cmds, sizeof cmds); me.skinref = 0;
	md.nummesh = 1; md.meshindex = put (main, &me, sizeof me);
	memset (&bp, 0, sizeof bp); strcpy (bp.name, "studio"); bp.nummodels = 1; bp.base = 1; bp.modelindex = put (main, &md, sizeof md);
	h.numbodyparts = 1; h.bodypartindex = put (main, &bp, sizeof bp);

	h.length = main->n;
	memcpy (main->b + hdroff, &h, sizeof h);
}

static volatile double sink;
static void anim_smoke (const studio_t *s);

/* touch everything a renderer would, through the accessors */
static void walk (const studio_t *s)
{
	const studiohdr_t *h = STUDIO_HDR (s), *th = STUDIO_TEXHDR (s);
	int i, j, k, b, c, f;
	double sum = 0;

	for (i = 0; i < h->numbones; i++) sum += Studio_Bone (s, i)->parent;
	for (i = 0; i < th->numtextures; i++)
	{
		const mstudiotexture_t *t = Studio_Texture (s, i);
		const unsigned char *p = Studio_TextureData (s, i);
		for (j = 0; j < t->width * t->height + 768; j++) sum += p[j];
	}
	for (i = 0; i < h->numskinfamilies; i++)
		for (j = 0; j < h->numskinref; j++) sum += Studio_SkinRef (s, i)[j];
	for (i = 0; i < h->numbodyparts; i++)
		for (b = 0; b < Studio_BodyPart (s, i)->nummodels; b++)
		{
			const mstudiomodel_t *m = Studio_BodyModel (s, i, b * Studio_BodyPart (s, i)->base);
			const float *v, *n; const unsigned char *vb;
			if (!m) continue;
			v = Studio_ModelVerts (s, m); n = Studio_ModelNorms (s, m); vb = Studio_ModelVertBones (s, m);
			for (j = 0; j < m->nummesh; j++)
			{
				const mstudiomesh_t *me = Studio_Mesh (s, m, j);
				const short *t = Studio_MeshCmds (s, me);
				sum += Studio_SkinRef (s, 0)[me->skinref];
				for (;;)
				{
					int cnt = *t++;
					if (!cnt) break;
					if (cnt < 0) cnt = -cnt;
					for (k = 0; k < cnt; k++, t += 4)
					{
						sum += (double)v[t[0]*3 + 2] + (double)n[t[1]*3 + 2] + vb[t[0]] + Studio_Bone (s, vb[t[0]])->parent;
					}
				}
			}
		}
	for (i = 0; i < h->numseq; i++)
	{
		const mstudioseqdesc_t *q = Studio_Seq (s, i);
		for (b = 0; b < q->numblends; b++)
		{
			const mstudioanim_t *a = Studio_SeqAnims (s, q, b);
			for (j = 0; j < h->numbones; j++)
				for (c = 0; c < 6; c++)
					for (f = 0; f < q->numframes; f++) sum += Studio_AnimValue (a + j, c, f);
		}
	}
	for (i = 0; i < h->numseq; i++)
	{
		static const unsigned char bl[3][2] = {{0,0},{128,64},{255,255}};
		static const unsigned char ct[4] = {0, 127, 255, 3};
		static float bt[STUDIO_MAXBONES][3][4];
		const mstudioseqdesc_t *q = Studio_Seq (s, i);
		for (j = 0; j < 3; j++)
		{
			Studio_SetupBones (s, i, 0.0f, bl[j], ct, 200, bt);
			Studio_SetupBones (s, i, (float)q->numframes * 0.37f * (j + 1), bl[j], ct, 0, bt);
			Studio_SetupBones (s, i, -3.0f, bl[j], ct, 0, bt);
			Studio_SetupBones (s, i, 1e9f, bl[j], ct, 0, bt);
			for (b = 0; b < h->numbones; b++) sum += bt[b][0][3];
		}
	}
	/* draw list: counts must match what Studio_BuildDraw writes, nothing non-finite, short buffers refused */
	{
		static float bt[STUDIO_MAXBONES][3][4];
		static const unsigned char nbl[2] = {0, 0}, nct[4] = {127, 127, 127, 127};
		static const studio_light_t lt = {0.4f, 0.6f, {0.0f, 0.0f, 1.0f}};
		int nv, nbt, got, out, fam;
		for (fam = -1; fam <= h->numskinfamilies; fam++)
		{
			studio_vert_t *vv; studio_batch_t *bb;
			if (!Studio_CountDraw (s, 0, &nv, &nbt)) continue;
			Studio_SetupBones (s, 0, 0.5f, nbl, nct, 0, bt);
			vv = malloc (nv * sizeof *vv); bb = malloc (nbt * sizeof *bb);
			got = Studio_BuildDraw (s, 0, fam, bt, &lt, vv, nv, bb, nbt, &out);
			if (got != nbt || out != nv) { printf ("FAIL draw counts %d/%d vs %d/%d\\n", got, out, nbt, nv); exit (1); }
			for (i = 0; i < nv; i++) sum += vv[i].pos[0] + vv[i].light;
			for (i = 0; i < nbt; i++)
				if (bb[i].texture < 0 || bb[i].texture >= STUDIO_TEXHDR (s)->numtextures || bb[i].first < 0 ||
				    bb[i].first + bb[i].count > nv) { printf ("FAIL draw batch %d\\n", i); exit (1); }
			if (nv > 0 && Studio_BuildDraw (s, 0, fam, bt, &lt, vv, nv - 1, bb, nbt, &out) != -1) { printf ("FAIL draw overflow not refused\\n"); exit (1); }
			free (vv); free (bb);
		}
	}
	anim_smoke (s);
	sink += sum;
}

/* ---- animation state machine ---- */

static int evlog[256], evn;
static void on_event (void *u, int ev, const char *opt) { (void)u; (void)opt; if (evn < 256) evlog[evn++] = ev; }
static int count_ev (int ev) { int i, n = 0; for (i = 0; i < evn; i++) if (evlog[i] == ev) n++; return n; }

#define CHECK(c) do { if (!(c)) { printf ("FAIL anim line %d: %s\n", __LINE__, #c); exit (1); } } while (0)

/* whatever the model, any mix of inputs and clock values must stay inside the model's tables */
static void anim_smoke (const studio_t *s)
{
	static studio_anim_t a;
	static float bt[STUDIO_MAXBONES][3][4];
	int i;
	double sum = 0;

	Studio_AnimInit (&a, s);
	Studio_AnimSetEventHandler (&a, on_event, NULL);
	for (i = 0; i < 40; i++)
	{
		float now = 0.07f * i;
		switch (i % 5)
		{
		case 0: Studio_AnimTrigger (&a, (studio_trigger_t)((i / 5) % STRIG_NUM), now); break;
		case 1: Studio_AnimPlaySeq (&a, i - 20, now); break;
		case 2: Studio_AnimRestart (&a, now); break;
		default: break;
		}
		Studio_AnimMatrices (&a, now + 0.01f, bt);
		sum += bt[0][0][3];
	}
	Studio_AnimMatrices (&a, 1.0e6f, bt);
	Studio_AnimMatrices (&a, 0.5f, bt);			/* clock back */
	Studio_AnimUpdate (&a, 1.0e30f);				/* ignored */
	sink += sum;
}

static void test_anim_modes (const studio_t *s);
static void test_anim (const studio_t *s)
{
	static studio_anim_t a;
	static float bt[STUDIO_MAXBONES][3][4];
	int i, n, prev, first, seen[2];
	float t;

	/* the model's sequences are found by label */
	Studio_AnimInit (&a, s);
	CHECK (a.set.idle == 0 && a.set.draw == 1 && a.set.numfire == 2 && a.set.fire[0] == 2 && a.set.fire[1] == 3);
	CHECK (a.set.reload == 4 && a.set.holster == 5);
	CHECK (a.state == SA_NONE);
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, 0.0f) == STRIG_REJECTED);	/* nothing is drawn yet */

	/* draw: a shot pressed a little early is remembered and happens when the draw ends */
	Studio_AnimSetEventHandler (&a, on_event, NULL);
	evn = 0;
	CHECK (Studio_AnimTrigger (&a, STRIG_DRAW, 0.0f) == STRIG_ACCEPTED);
	CHECK (a.state == SA_DRAW && a.seq == 1);
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, 0.05f) == STRIG_DEFERRED);
	CHECK (a.state == SA_DRAW);
	Studio_AnimUpdate (&a, 0.25f);
	CHECK (a.state == SA_FIRE && (a.seq == 2 || a.seq == 3));
	CHECK (count_ev (7002) == 1);					/* the draw event on its last frame, once */
	CHECK (count_ev (7001) == 1);					/* the shot's frame-0 event, delivered on entry */
	Studio_AnimUpdate (&a, 0.5f);					/* the shot ended at 0.4 */
	CHECK (a.state == SA_IDLE && a.seq == 0);

	/* what may interrupt what */
	Studio_AnimInit (&a, s);
	Studio_AnimSetEventHandler (&a, on_event, NULL);
	evn = 0;
	Studio_AnimPlaySeq (&a, 0, 0.0f);
	CHECK (a.state == SA_IDLE);
	CHECK (Studio_AnimTrigger (&a, STRIG_RELOAD, 0.1f) == STRIG_ACCEPTED && a.state == SA_RELOAD);
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, 0.15f) == STRIG_REJECTED && a.state == SA_RELOAD);
	CHECK (Studio_AnimTrigger (&a, STRIG_RELOAD, 0.15f) == STRIG_REJECTED);
	CHECK (Studio_AnimTrigger (&a, STRIG_HOLSTER, 0.16f) == STRIG_ACCEPTED && a.state == SA_HOLSTER);
	CHECK (count_ev (7004) == 0);					/* the cancelled reload never got to its sound */
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, 0.2f) == STRIG_REJECTED);
	Studio_AnimUpdate (&a, 0.5f);
	CHECK (a.state == SA_HOLSTERED && Studio_AnimHidden (&a));
	n = evn;
	Studio_AnimUpdate (&a, 3.0f);
	CHECK (evn == n);							/* a put-away weapon replays nothing */
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, 3.0f) == STRIG_REJECTED);
	CHECK (Studio_AnimTrigger (&a, STRIG_DRAW, 3.0f) == STRIG_ACCEPTED && a.state == SA_DRAW && !Studio_AnimHidden (&a));

	/* events: each exactly once, in order, however finely the clock is stepped */
	Studio_AnimInit (&a, s);
	Studio_AnimSetEventHandler (&a, on_event, NULL);
	evn = 0;
	Studio_AnimPlaySeq (&a, 4, 0.0f);
	for (i = 1; i <= 100; i++)
		Studio_AnimUpdate (&a, i * 0.01f);
	CHECK (count_ev (7004) == 1 && evlog[0] == 7004);
	CHECK (a.state == SA_IDLE && count_ev (5001) >= 3);		/* idle loops, its event comes round each time */

	/* shots alternate between the model's shot sequences and never repeat one back to back */
	Studio_AnimInit (&a, s);
	Studio_AnimPlaySeq (&a, 0, 0.0f);
	prev = -1; seen[0] = seen[1] = 0;
	for (i = 0; i < 24; i++)
	{
		t = 1.0f + i * 0.5f;
		CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, t) == STRIG_ACCEPTED && a.state == SA_FIRE);
		CHECK (a.seq == 2 || a.seq == 3);
		if (prev >= 0) CHECK (a.seq != prev);
		prev = a.seq;
		seen[a.seq - 2] = 1;
	}
	CHECK (seen[0] && seen[1]);
	first = a.seq;
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, t + 0.05f) == STRIG_ACCEPTED && a.seq != first);	/* refire mid-shot */

	/* the game picking sequences directly */
	Studio_AnimInit (&a, s);
	Studio_AnimPlaySeq (&a, 4, 0.0f); CHECK (a.state == SA_RELOAD);
	Studio_AnimPlaySeq (&a, 1, 0.1f); CHECK (a.state == SA_DRAW);
	Studio_AnimPlaySeq (&a, 5, 0.2f); CHECK (a.state == SA_HOLSTER);
	Studio_AnimPlaySeq (&a, 3, 0.3f); CHECK (a.state == SA_FIRE && a.seq == 3);
	Studio_AnimPlaySeq (&a, 99, 0.4f); CHECK (a.state == SA_IDLE && a.seq == 0);
	Studio_AnimPlaySeq (&a, -5, 0.5f); CHECK (a.state == SA_IDLE && a.seq == 0);

	/* restart replays the sequence and its events */
	Studio_AnimInit (&a, s);
	Studio_AnimSetEventHandler (&a, on_event, NULL);
	evn = 0;
	Studio_AnimPlaySeq (&a, 2, 0.0f);
	CHECK (count_ev (7001) == 1);
	Studio_AnimRestart (&a, 0.05f);
	CHECK (count_ev (7001) == 2 && a.state == SA_FIRE);

	/* crossfade: starts on a switch, ends on time, can be turned off, poses stay finite */
	Studio_AnimInit (&a, s);
	Studio_AnimPlaySeq (&a, 0, 0.0f);
	CHECK (!a.fading);								/* first sequence: nothing to fade from */
	CHECK (Studio_AnimTrigger (&a, STRIG_RELOAD, 1.0f) == STRIG_ACCEPTED);
	CHECK (a.fading && a.fade_len > 0.0f);
	Studio_AnimMatrices (&a, 1.02f, bt);
	CHECK (a.fading && bt[1][0][3] == bt[1][0][3] && bt[0][0][3] == bt[0][0][3]);
	Studio_AnimUpdate (&a, 1.0f + a.fade_len + 0.01f);
	CHECK (!a.fading);
	a.fade_scale = 0.0f;
	Studio_AnimPlaySeq (&a, 2, 5.0f);
	CHECK (!a.fading);

	/* the clock jumping back (new map) keeps the state and the time already spent in it */
	Studio_AnimInit (&a, s);
	Studio_AnimPlaySeq (&a, 2, 10.0f);
	Studio_AnimUpdate (&a, 10.05f);
	CHECK (a.state == SA_FIRE);
	Studio_AnimUpdate (&a, 2.0f);
	CHECK (a.state == SA_FIRE && fabs (Studio_AnimFrame (&a, 2.0f) - 0.5) < 1e-3);
	Studio_AnimUpdate (&a, 2.5f);
	CHECK (a.state == SA_IDLE);
	Studio_AnimUpdate (&a, 1.0e6f);						/* a huge jump neither hangs nor leaves idle */
	CHECK (a.state == SA_IDLE);
	Studio_AnimUpdate (&a, 1.0e30f);					/* absurd clock values are ignored */
	CHECK (a.state == SA_IDLE);
}

/* unsilenced set, silencer and shotgun sequences */
static void test_anim_modes (const studio_t *s)
{
	static studio_anim_t a;
	int i;

	Studio_AnimInit (&a, s);
	/* plain set never contains the unsil labels; the unsil set has what the model has, the rest falls back */
	CHECK (a.sets[0].idle == 0 && a.sets[0].draw == 1 && a.sets[0].numfire == 2 && a.sets[0].reload == 4);
	CHECK (a.sets[1].idle == 6 && a.sets[1].draw == 8 && a.sets[1].numfire == 1 && a.sets[1].fire[0] == 7);
	CHECK (a.sets[1].reload == -1 && a.sets[1].holster == -1);          /* the empty dry-fire one is not a shot */
	CHECK (a.set.role[SROLE_ATTACH] == 9 && a.set.role[SROLE_DETACH] == 10);
	CHECK (a.set.role[SROLE_SHELL_START] == 11 && a.set.role[SROLE_SHELL_INSERT] == 12 && a.set.role[SROLE_SHELL_END] == 13);

	Studio_AnimSetUnsil (&a, 1);
	CHECK (a.unsil == 1 && a.set.idle == 6 && a.set.draw == 8 && a.set.numfire == 1 && a.set.fire[0] == 7);
	CHECK (a.set.reload == 4 && a.set.holster == 5);                    /* fell back to the plain ones */
	CHECK (a.set.role[SROLE_ATTACH] == 9);                              /* roles are shared */
	CHECK (Studio_AnimTrigger (&a, STRIG_DRAW, 1.0f) == STRIG_ACCEPTED && a.seq == 8);
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, 1.0f) == STRIG_DEFERRED);   /* still drawing */
	Studio_AnimUpdate (&a, 1.6f);                                       /* draw ended, idle_unsil running */
	CHECK (a.state == SA_IDLE && a.seq == 6);
	CHECK (Studio_AnimTrigger (&a, STRIG_FIRE, 2.0f) == STRIG_ACCEPTED && a.seq == 7);
	Studio_AnimSetUnsil (&a, 0);                                        /* the swap waits for the shot to end... */
	CHECK (a.seq == 7);
	Studio_AnimUpdate (&a, 2.5f);
	CHECK (a.state == SA_IDLE && a.seq == 0);                           /* ...then idle is the plain one */
	Studio_AnimSetUnsil (&a, 1);                                        /* a playing idle swaps at once */
	CHECK (a.state == SA_IDLE && a.seq == 6);
	Studio_AnimSetUnsil (&a, 1);
	CHECK (a.seq == 6);                                                 /* no change, no restart */

	/* one-shot roles: play once as CUSTOM, then idle; events delivered */
	evn = 0; Studio_AnimSetEventHandler (&a, on_event, 0);
	CHECK (Studio_AnimPlayRole (&a, SROLE_ATTACH, 5.0f) == STRIG_ACCEPTED);
	CHECK (a.state == SA_CUSTOM && a.seq == 9);
	Studio_AnimUpdate (&a, 5.5f);
	CHECK (count_ev (7020) == 1);
	Studio_AnimUpdate (&a, 6.0f);
	CHECK (a.state == SA_IDLE && a.seq == 6);
	CHECK (Studio_AnimPlayRole (&a, SROLE_SHELL_INSERT, 7.0f) == STRIG_ACCEPTED && a.seq == 12);
	CHECK (Studio_AnimPlayRole (&a, SROLE_SHELL_INSERT, 7.05f) == STRIG_ACCEPTED && a.seq == 12);   /* next shell cuts in */
	CHECK (Studio_AnimPlayRole (&a, SROLE_NUM, 7.1f) == STRIG_REJECTED);
	CHECK (Studio_AnimPlayRole (&a, (studio_role_t)-1, 7.1f) == STRIG_REJECTED);
	/* not while the weapon is down or was never drawn */
	CHECK (Studio_AnimTrigger (&a, STRIG_HOLSTER, 8.0f) == STRIG_ACCEPTED);
	CHECK (Studio_AnimPlayRole (&a, SROLE_ATTACH, 8.1f) == STRIG_REJECTED);
	Studio_AnimInit (&a, s);
	CHECK (Studio_AnimPlayRole (&a, SROLE_ATTACH, 0.0f) == STRIG_REJECTED);
	/* a model with none of these: everything is rejected, unsil is a no-op */
	for (i = 0; i < SROLE_NUM; i++)
		a.set.role[i] = -1;
	Studio_AnimTrigger (&a, STRIG_DRAW, 0.0f);
	CHECK (Studio_AnimPlayRole (&a, SROLE_DETACH, 0.5f) == STRIG_REJECTED);
}

static int run_one (const unsigned char *m, int msz, const unsigned char *t, int tsz, const unsigned char *g, int gsz)
{
	studio_t s;
	const char *err;
	memset (&s, 0, sizeof s);
	s.data = m; s.size = msz;
	if (t) { s.tex = t; s.texsize = tsz; }
	if (g) { s.seq[1] = g; s.seqsize[1] = gsz; }
	err = Studio_CheckHeader (m, msz);
	if (err) return 0;
	err = Studio_Validate (&s);
	if (err) return 0;
	Studio_BuildBoneTree (&s);
	walk (&s);
	return 1;
}

static unsigned char *dup (const unsigned char *src, int n)
{
	unsigned char *p = malloc (n ? n : 1);
	memcpy (p, src, n);
	return p;
}

int main (int argc, char **argv)
{
	static blob_t sm, st, sg, pm, pt, pg;
	int iters = argc > 1 ? atoi (argv[1]) : 20000, it, accepted = 0, variant;
	const char *err;
	studio_t s;

	build (&sm, &st, &sg, 0);
	build (&pm, &pt, &pg, 1);

	/* 1. well-formed models must validate and walk */
	memset (&s, 0, sizeof s); s.data = sm.b; s.size = sm.n;
	if ((err = Studio_Validate (&s))) { printf ("FAIL embedded model rejected: %s\n", err); return 1; }
	Studio_BuildBoneTree (&s);
	walk (&s);
	if (Studio_NeedsTextureFile (pm.b) != 1 || Studio_NeedsTextureFile (sm.b) != 0) { printf ("FAIL NeedsTextureFile\n"); return 1; }
	memset (&s, 0, sizeof s); s.data = pm.b; s.size = pm.n; s.tex = pt.b; s.texsize = pt.n; s.seq[1] = pg.b; s.seqsize[1] = pg.n;
	if ((err = Studio_Validate (&s))) { printf ("FAIL split model rejected: %s\n", err); return 1; }
	walk (&s);
	if (Studio_AnimValue (Studio_SeqAnims (&s, Studio_Seq (&s, 0), 0) + 1, 3, 0) != 100 ||
	    Studio_AnimValue (Studio_SeqAnims (&s, Studio_Seq (&s, 0), 0) + 1, 3, 1) != 200 ||
	    Studio_AnimValue (Studio_SeqAnims (&s, Studio_Seq (&s, 0), 0) + 1, 3, 2) != 300 ||
	    Studio_AnimValue (Studio_SeqAnims (&s, Studio_Seq (&s, 0), 0), 3, 2) != 0)
	{ printf ("FAIL anim decode\n"); return 1; }

	/* optional: a real single-file model given as argv[2] must validate and walk */
	if (argc > 2)
	{
		FILE *f = fopen (argv[2], "rb");
		unsigned char *d; long n;
		if (!f) { printf ("FAIL cannot open %s\n", argv[2]); return 1; }
		fseek (f, 0, SEEK_END); n = ftell (f); fseek (f, 0, SEEK_SET);
		d = malloc (n); if (fread (d, 1, n, f) != (size_t)n) { printf ("FAIL read\n"); return 1; } fclose (f);
		memset (&s, 0, sizeof s); s.data = d; s.size = (int)n;
		if ((err = Studio_Validate (&s))) { printf ("FAIL %s: %s\n", argv[2], err); return 1; }
		Studio_BuildBoneTree (&s);
		walk (&s);
		printf ("real model %s: ok\n", argv[2]);
		free (d);
	}

	/* pose: root at x=5; child driven by controller 0 (+0..10 on x) and a rotation about x */
	{
		static float bt[STUDIO_MAXBONES][3][4];
		static const unsigned char nb[2] = {0, 0};
		unsigned char ct[4] = {0, 0, 0, 0};
		float c;
		memset (&s, 0, sizeof s); s.data = sm.b; s.size = sm.n;
		Studio_Validate (&s); Studio_BuildBoneTree (&s);
		Studio_SetupBones (&s, 0, 1.0f, nb, ct, 0, bt);
		c = (float)cos (0.2);
		if (fabs (bt[0][0][3] - 5.0) > 1e-4 || fabs (bt[1][0][3] - 5.0) > 1e-4 || fabs (bt[1][1][1] - c) > 1e-4)
		{ printf ("FAIL pose frame 1: %f %f %f\n", bt[0][0][3], bt[1][0][3], bt[1][1][1]); return 1; }
		Studio_SetupBones (&s, 0, 0.5f, nb, ct, 0, bt);		/* halfway between 0.1 and 0.2 rad */
		if (fabs (bt[1][1][1] - cos (0.15)) > 1e-4) { printf ("FAIL pose interpolation: %f\n", bt[1][1][1]); return 1; }
		ct[0] = 255;
		Studio_SetupBones (&s, 0, 0.0f, nb, ct, 0, bt);
		if (fabs (bt[1][0][3] - 15.0) > 1e-4) { printf ("FAIL controller: %f\n", bt[1][0][3]); return 1; }
		Studio_SetupBones (&s, 0, 2.5f, nb, ct, 0, bt);		/* non-looping: clamps to last frame (0.3 rad) */
		if (fabs (bt[1][1][1] - cos (0.3)) > 1e-4) { printf ("FAIL clamp: %f\n", bt[1][1][1]); return 1; }
	}

	/* bone tree: root(0) -> child(1) */
	memset (&s, 0, sizeof s); s.data = sm.b; s.size = sm.n;
	Studio_Validate (&s); Studio_BuildBoneTree (&s);
	if (s.bones.firstroot != 0 || s.bones.nextsibling[0] != -1 || s.bones.firstchild[0] != 1 ||
	    s.bones.firstchild[1] != -1 || s.bones.parent[1] != 0 || s.bones.depth[1] != 1 ||
	    !Studio_BoneHasAncestor (&s.bones, 1, 0) || Studio_BoneHasAncestor (&s.bones, 0, 1))
	{ printf ("FAIL bone tree\n"); return 1; }

	/* animation state machine */
	test_anim (&s);
	test_anim_modes (&s);

	/* 2. split model without its extra files must be rejected, not crash */
	memset (&s, 0, sizeof s); s.data = pm.b; s.size = pm.n;
	if (!Studio_Validate (&s)) { printf ("FAIL split model accepted without T file\n"); return 1; }
	s.tex = pt.b; s.texsize = pt.n;
	if (!Studio_Validate (&s)) { printf ("FAIL split model accepted without sequence group file\n"); return 1; }

	/* 3. mutation + truncation fuzz */
	srand (12345);
	for (it = 0; it < iters; it++)
	{
		blob_t *bm, *bt, *bg;
		int msz, tsz, gsz, nmut, i;
		unsigned char *m, *t = NULL, *g = NULL;
		variant = it & 1;
		bm = variant ? &pm : &sm; bt = &pt; bg = &pg;
		msz = bm->n; tsz = bt->n; gsz = bg->n;
		if (it % 7 == 0) msz = rand () % (msz + 1);		/* truncate */
		if (variant && it % 11 == 0) tsz = rand () % (tsz + 1);
		if (variant && it % 13 == 0) gsz = rand () % (gsz + 1);
		m = dup (bm->b, msz);
		if (variant) { t = dup (bt->b, tsz); g = dup (bg->b, gsz); }
		nmut = 1 + rand () % 4;
		for (i = 0; i < nmut; i++)
		{
			int which = variant ? rand () % 3 : 0;
			int sz = which == 0 ? msz : which == 1 ? tsz : gsz;
			unsigned char *p = which == 0 ? m : which == 1 ? t : g;
			if (!sz) continue;
			if (rand () % 3 == 0) p[rand () % sz] = (unsigned char)rand ();
			else if (rand () % 2) p[rand () % sz] ^= (unsigned char)(1 << (rand () % 8));
			else { int at = rand () % sz; p[at] = (rand () % 2) ? 0xff : 0x00; if (at + 1 < sz) p[at + 1] = p[at]; }
		}
		accepted += run_one (m, msz, t, tsz, g, gsz);
		free (m); free (t); free (g);
	}
	printf ("OK (incl. animation state machine): %d iterations, %d mutated models still valid (all walked cleanly)\n", iters, accepted);
	return 0;
}
