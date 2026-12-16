/* cs16q: studio model animation state machine. See studio_anim.h. */
#include <math.h>
#include <string.h>
#include "studio_anim.h"

/* ---- finding the sequences ---- */

static int lower (int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int label_is (const char *label, const char *name, int prefix_only)
{
	int i;
	for (i = 0; name[i]; i++)
		if (lower ((unsigned char)label[i]) != name[i])
			return 0;
	return prefix_only ? 1 : label[i] == 0;
}

static int label_has (const char *label, const char *word)
{
	int i;
	for (i = 0; label[i]; i++)
		if (label_is (label + i, word, 1))
			return 1;
	return 0;
}

/* labels are not guaranteed to be terminated: copy, terminate */
static void seq_label (const studio_t *s, int i, char l[33])
{
	memcpy (l, Studio_Seq (s, i)->label, 32);
	l[32] = 0;
}

/* sequences that belong to the set being built: "unsil" ones only (want 1) or all the others (want 0) */
static int usable (const studio_t *s, int i, int want_unsil)
{
	char l[33];
	seq_label (s, i, l);
	return label_has (l, "unsil") == want_unsil;
}

/* first sequence whose label is exactly one of names (in order), else starts with one of them */
static int find_seq (const studio_t *s, const char *const *names, int want_unsil)
{
	int n = STUDIO_HDR (s)->numseq, i, k;
	char l[33];
	for (k = 0; names[k]; k++)
		for (i = 0; i < n; i++)
		{
			seq_label (s, i, l);
			if (label_is (l, names[k], 0) && usable (s, i, want_unsil))
				return i;
		}
	for (k = 0; names[k]; k++)
		for (i = 0; i < n; i++)
		{
			seq_label (s, i, l);
			if (label_is (l, names[k], 1) && usable (s, i, want_unsil))
				return i;
		}
	return -1;
}

static void classify (const studio_t *s, studio_animset_t *set, int want_unsil)
{
	static const char *const idle[] = {"idle1", "idle", NULL};
	static const char *const draw[] = {"draw", "deploy", "pullout", NULL};
	static const char *const reload[] = {"reload", NULL};
	static const char *const holster[] = {"holster", "putaway", "undeploy", NULL};
	static const char *const attach[] = {"add_silencer", "attach_silencer", "silencer_on", "attach", NULL};
	static const char *const detach[] = {"detach_silencer", "remove_silencer", "silencer_off", "detach", NULL};
	static const char *const shstart[] = {"start_reload", "reload_start", "startreload", NULL};
	static const char *const shins[] = {"insert", "reload_insert", NULL};
	static const char *const shend[] = {"after_reload", "reload_end", "end_reload", "pump", NULL};
	int n = STUDIO_HDR (s)->numseq, i, k;

	memset (set, 0, sizeof *set);
	set->idle = find_seq (s, idle, want_unsil);
	set->draw = find_seq (s, draw, want_unsil);
	set->reload = find_seq (s, reload, want_unsil);
	set->holster = find_seq (s, holster, want_unsil);
	set->role[SROLE_ATTACH] = want_unsil ? -1 : find_seq (s, attach, 0);
	set->role[SROLE_DETACH] = want_unsil ? -1 : find_seq (s, detach, 0);
	set->role[SROLE_SHELL_START] = want_unsil ? -1 : find_seq (s, shstart, 0);
	set->role[SROLE_SHELL_INSERT] = want_unsil ? -1 : find_seq (s, shins, 0);
	set->role[SROLE_SHELL_END] = want_unsil ? -1 : find_seq (s, shend, 0);

	/* every shot sequence (shoot1, shoot2, ...); dry-fire ones are not shots */
	for (i = 0; i < n && set->numfire < STUDIO_ANIM_MAXFIRE; i++)
	{
		static const char *const shot[] = {"shoot", "fire", "attack", NULL};
		char l[33];
		int hit = 0;
		seq_label (s, i, l);
		if (!usable (s, i, want_unsil))
			continue;
		for (k = 0; shot[k]; k++)
			if (label_is (l, shot[k], 1))
				hit = 1;
		if (hit && !label_has (l, "empty") && !label_has (l, "dry"))
			set->fire[set->numfire++] = i;
	}
}

void Studio_AnimClassify (const studio_t *s, studio_animset_t *set) { classify (s, set, 0); }
void Studio_AnimClassifyUnsil (const studio_t *s, studio_animset_t *set) { classify (s, set, 1); }

/* ---- timing ---- */

static float seq_fps (const mstudioseqdesc_t *q) { return q->fps > 0.0f ? q->fps : 30.0f; }

/* seconds from the first frame to the last one (one loop period for looping sequences) */
static float seq_len (const mstudioseqdesc_t *q)
{
	int frames = q->numframes > 1 ? q->numframes - 1 : 1;
	return (float)frames / seq_fps (q);
}

static int state_loops (const studio_anim_t *a)
{
	if (a->state == SA_IDLE) return 1;
	if (a->state == SA_CUSTOM) return (Studio_Seq (a->s, a->seq)->flags & STUDIO_LOOPING) != 0;
	return 0;
}

float Studio_AnimFrame (const studio_anim_t *a, float now)
{
	const mstudioseqdesc_t *q = Studio_Seq (a->s, a->seq);
	float f, last = (float)(q->numframes - 1);
	if (q->numframes <= 1) return 0.0f;
	f = (now - a->start) * seq_fps (q);
	if (!(f > 0.0f)) return 0.0f;
	if (state_loops (a)) return fmodf (f, last);
	return f > last ? last : f;
}

/* ---- events ---- */

/* deliver the events with from < frame <= to */
static void dispatch (studio_anim_t *a, float from, float to)
{
	const mstudioseqdesc_t *q;
	const mstudioevent_t *ev;
	int i;

	if (!a->event_fn || to <= from)
		return;
	q = Studio_Seq (a->s, a->seq);
	if (q->numevents <= 0)
		return;
	ev = (const mstudioevent_t *)(a->s->data + q->eventindex);
	a->busy = 1;
	for (i = 0; i < q->numevents; i++)
		if ((float)ev[i].frame > from && (float)ev[i].frame <= to)
		{
			char opt[65];
			memcpy (opt, ev[i].options, 64);
			opt[64] = 0;
			a->event_fn (a->user, ev[i].event, opt);
		}
	a->busy = 0;
}

/* ---- transitions ---- */

static float fade_time (studio_state_t from, studio_state_t to)
{
	if (from == SA_NONE || from == SA_HOLSTERED) return 0.0f;
	switch (to)
	{
	case SA_FIRE: return 0.03f;         /* shots are snappy */
	case SA_IDLE: return from == SA_FIRE ? 0.12f : 0.15f;
	case SA_HOLSTERED: return 0.0f;
	default: return 0.10f;
	}
}

/* what each input does in each state */
static const unsigned char rules[SA_NUMSTATES][STRIG_NUM] = {
	/*               DRAW             FIRE             RELOAD           HOLSTER */
	/* NONE      */ {STRIG_ACCEPTED,  STRIG_REJECTED,  STRIG_REJECTED,  STRIG_REJECTED},
	/* DRAW      */ {STRIG_ACCEPTED,  STRIG_DEFERRED,  STRIG_DEFERRED,  STRIG_ACCEPTED},
	/* IDLE      */ {STRIG_ACCEPTED,  STRIG_ACCEPTED,  STRIG_ACCEPTED,  STRIG_ACCEPTED},
	/* FIRE      */ {STRIG_ACCEPTED,  STRIG_ACCEPTED,  STRIG_ACCEPTED,  STRIG_ACCEPTED},
	/* RELOAD    */ {STRIG_ACCEPTED,  STRIG_REJECTED,  STRIG_REJECTED,  STRIG_ACCEPTED},
	/* HOLSTER   */ {STRIG_ACCEPTED,  STRIG_REJECTED,  STRIG_REJECTED,  STRIG_REJECTED},
	/* HOLSTERED */ {STRIG_ACCEPTED,  STRIG_REJECTED,  STRIG_REJECTED,  STRIG_REJECTED},
	/* CUSTOM    */ {STRIG_ACCEPTED,  STRIG_ACCEPTED,  STRIG_ACCEPTED,  STRIG_ACCEPTED},
};

void Studio_AnimPose (const studio_anim_t *a, float now, studio_pose_t *out)
{
	static studio_pose_t cur;
	int n = STUDIO_HDR (a->s)->numbones;
	int blending = a->fading && a->fade_len > 0.0f;

	Studio_SamplePose (a->s, a->seq, Studio_AnimFrame (a, now), a->blend, a->ctl, a->mouth, blending ? &cur : out);
	if (blending)
	{
		float w = (now - a->fade_start) / a->fade_len;
		if (!(w > 0.0f)) w = 0.0f;
		if (w > 1.0f) w = 1.0f;
		w = w * w * (3.0f - 2.0f * w);          /* smoothstep: no sudden start or stop */
		Studio_BlendPoses (&a->snap, &cur, w, n, out);
	}
}

/* switch to a new state/sequence at time t; crossfades from whatever pose is showing at t */
static void enter (studio_anim_t *a, studio_state_t state, int seq, float t)
{
	float fade = a->fade_scale * fade_time (a->state, state);

	if (fade > 0.0f && a->state != SA_NONE)
	{
		Studio_AnimPose (a, t, &a->snap);       /* aliasing is fine: the blend reads snap before writing it */
		a->fading = 1;
		a->fade_start = t;
		a->fade_len = fade;
	}
	else
		a->fading = 0;
	a->state = state;
	a->seq = seq;
	a->start = t;
	a->prev_frame = -1.0f;
	a->deferred = 0;
}

static int pick_fire (studio_anim_t *a)
{
	int i;
	if (a->set.numfire <= 0) return -1;
	i = 0;
	if (a->set.numfire > 1)
	{
		a->rng = a->rng * 1664525u + 1013904223u;
		i = (int)((a->rng >> 16) % (unsigned)a->set.numfire);
		if (i == a->lastfire) i = (i + 1) % a->set.numfire;     /* never the same animation twice in a row */
	}
	a->lastfire = i;
	return a->set.fire[i];
}

/* do an input that the rules allow; 0 if the model has no sequence for it */
static int apply (studio_anim_t *a, studio_trigger_t trig, float t)
{
	int seq;
	switch (trig)
	{
	case STRIG_DRAW:
		if (a->set.draw >= 0)
			enter (a, SA_DRAW, a->set.draw, t);
		else
			enter (a, SA_IDLE, a->set.idle >= 0 ? a->set.idle : 0, t);
		return 1;
	case STRIG_FIRE:
		seq = pick_fire (a);
		if (seq < 0) return 0;
		enter (a, SA_FIRE, seq, t);
		return 1;
	case STRIG_RELOAD:
		if (a->set.reload < 0) return 0;
		enter (a, SA_RELOAD, a->set.reload, t);
		return 1;
	case STRIG_HOLSTER:
		if (a->set.holster >= 0)
			enter (a, SA_HOLSTER, a->set.holster, t);
		else
			enter (a, SA_HOLSTERED, a->seq, t);     /* nothing to play: just put it away */
		return 1;
	default:
		return 0;
	}
}

/* the sequence ran to its end at time t: go where the state says */
static int finish (studio_anim_t *a, float t)
{
	int d = a->deferred;
	float dt = a->deferred_time;

	switch (a->state)
	{
	case SA_DRAW: case SA_FIRE: case SA_RELOAD:
		enter (a, SA_IDLE, a->set.idle >= 0 ? a->set.idle : a->seq, t);
		break;
	case SA_CUSTOM:
		if (a->set.idle < 0) return 0;              /* nothing to return to: hold the last frame */
		enter (a, SA_IDLE, a->set.idle, t);
		break;
	case SA_HOLSTER:
		enter (a, SA_HOLSTERED, a->seq, t);
		a->fading = 0;
		return 0;
	default:
		return 0;
	}
	/* an input that arrived a moment too early gets its turn now */
	if (d && t - dt <= STUDIO_ANIM_DEFER && rules[a->state][d - 1] == STRIG_ACCEPTED)
		apply (a, (studio_trigger_t)(d - 1), t);
	return 1;
}

void Studio_AnimUpdate (studio_anim_t *a, float now)
{
	int guard;

	if (a->busy || !(now > -1.0e9f && now < 1.0e9f))        /* busy, NaN or absurd clock: ignore */
		return;
	if (a->state == SA_NONE || a->state == SA_HOLSTERED)     /* nothing plays, so no events either */
	{
		a->now = now;
		return;
	}
	if (now < a->now)                               /* clock went backwards (new map): keep elapsed times */
	{
		float shift = now - a->now;
		a->start += shift;
		a->fade_start += shift;
		a->deferred_time += shift;
	}
	a->now = now;

	for (guard = 0; guard < 16; guard++)
	{
		const mstudioseqdesc_t *q = Studio_Seq (a->s, a->seq);
		float len = seq_len (q), elapsed = now - a->start, last = (float)(q->numframes > 1 ? q->numframes - 1 : 0);

		if (elapsed < len)
		{
			float f = Studio_AnimFrame (a, now);
			dispatch (a, a->prev_frame, f);
			a->prev_frame = f;
			break;
		}
		dispatch (a, a->prev_frame, last);              /* the rest of this run, including the last frame */
		a->prev_frame = last;
		if (state_loops (a))
		{
			a->start += len;                            /* wrap: the next run starts where this one ended */
			a->prev_frame = -1.0f;
			continue;
		}
		if (!finish (a, a->start + len))
			break;
	}
	if (guard == 16)                                    /* absurd time jump: stop catching up */
		a->start = now;
	if (a->fading && now - a->fade_start >= a->fade_len)
		a->fading = 0;
}

studio_trigresult_t Studio_AnimTrigger (studio_anim_t *a, studio_trigger_t trig, float now)
{
	int r;

	if (a->busy || (int)trig < 0 || trig >= STRIG_NUM)
		return STRIG_REJECTED;
	Studio_AnimUpdate (a, now);
	r = rules[a->state][trig];
	if (r == STRIG_DEFERRED)
	{
		a->deferred = (int)trig + 1;
		a->deferred_time = now;
		return STRIG_DEFERRED;
	}
	if (r == STRIG_REJECTED || !apply (a, trig, now))
		return STRIG_REJECTED;
	Studio_AnimUpdate (a, now);                         /* frame-0 events fire right away */
	return STRIG_ACCEPTED;
}

void Studio_AnimPlaySeq (studio_anim_t *a, int seq, float now)
{
	studio_state_t st = SA_CUSTOM;
	int i;

	if (a->busy) return;
	if (seq < 0 || seq >= STUDIO_HDR (a->s)->numseq) seq = 0;
	Studio_AnimUpdate (a, now);
	if (seq == a->set.draw) st = SA_DRAW;
	else if (seq == a->set.idle) st = SA_IDLE;
	else if (seq == a->set.reload) st = SA_RELOAD;
	else if (seq == a->set.holster) st = SA_HOLSTER;
	else
		for (i = 0; i < a->set.numfire; i++)
			if (seq == a->set.fire[i]) { st = SA_FIRE; a->lastfire = i; }
	enter (a, st, seq, now);
	Studio_AnimUpdate (a, now);
}

void Studio_AnimRestart (studio_anim_t *a, float now)
{
	if (a->busy || a->state == SA_NONE) return;
	Studio_AnimUpdate (a, now);
	enter (a, a->state, a->seq, now);
	Studio_AnimUpdate (a, now);
}

void Studio_AnimMatrices (studio_anim_t *a, float now, float out[STUDIO_MAXBONES][3][4])
{
	static studio_pose_t pose;
	Studio_AnimUpdate (a, now);
	Studio_AnimPose (a, now, &pose);
	Studio_PoseToMatrices (a->s, &pose, out);
}

int Studio_AnimHidden (const studio_anim_t *a) { return a->state == SA_HOLSTERED; }

const char *Studio_AnimStateName (studio_state_t st)
{
	static const char *const names[SA_NUMSTATES] = {"none", "draw", "idle", "fire", "reload", "holster", "holstered", "custom"};
	return (unsigned)st < SA_NUMSTATES ? names[st] : "?";
}

/* ---- setup ---- */

void Studio_AnimInit (studio_anim_t *a, const studio_t *s)
{
	memset (a, 0, sizeof *a);
	a->s = s;
	Studio_AnimClassify (s, &a->sets[0]);
	Studio_AnimClassifyUnsil (s, &a->sets[1]);
	a->set = a->sets[0];
	a->state = SA_NONE;
	a->lastfire = -1;
	a->rng = 0x9E3779B9u;
	a->fade_scale = 1.0f;
	a->prev_frame = -1.0f;
	a->ctl[0] = a->ctl[1] = a->ctl[2] = a->ctl[3] = 127;
}

/* the unsil set with every missing piece taken from the plain one */
static void merge_unsil (studio_animset_t *out, const studio_animset_t *plain, const studio_animset_t *un)
{
	int i;
	*out = *plain;
	if (un->idle >= 0) out->idle = un->idle;
	if (un->draw >= 0) out->draw = un->draw;
	if (un->reload >= 0) out->reload = un->reload;
	if (un->holster >= 0) out->holster = un->holster;
	if (un->numfire > 0)
	{
		out->numfire = un->numfire;
		for (i = 0; i < un->numfire; i++)
			out->fire[i] = un->fire[i];
	}
}

void Studio_AnimSetUnsil (studio_anim_t *a, int on)
{
	int old_idle = a->set.idle;

	on = on ? 1 : 0;
	if (a->busy || on == a->unsil)
		return;
	a->unsil = on;
	if (on)
		merge_unsil (&a->set, &a->sets[0], &a->sets[1]);
	else
		a->set = a->sets[0];
	a->lastfire = -1;
	/* an idle that is playing right now changes with it; anything else finishes first */
	if (a->state == SA_IDLE && a->seq == old_idle && a->set.idle >= 0 && a->set.idle != old_idle)
		enter (a, SA_IDLE, a->set.idle, a->now);
}

studio_trigresult_t Studio_AnimPlayRole (studio_anim_t *a, studio_role_t role, float now)
{
	int seq;

	if (a->busy || (int)role < 0 || role >= SROLE_NUM)
		return STRIG_REJECTED;
	seq = a->set.role[role];
	if (seq < 0)
		return STRIG_REJECTED;
	Studio_AnimUpdate (a, now);
	if (a->state == SA_NONE || a->state == SA_HOLSTER || a->state == SA_HOLSTERED)
		return STRIG_REJECTED;
	enter (a, SA_CUSTOM, seq, now);
	Studio_AnimUpdate (a, now);                         /* frame-0 events fire right away */
	return STRIG_ACCEPTED;
}

void Studio_AnimSetEventHandler (studio_anim_t *a, studio_event_fn fn, void *user) { a->event_fn = fn; a->user = user; }
void Studio_AnimSetSeed (studio_anim_t *a, unsigned int seed) { a->rng = seed ? seed : 0x9E3779B9u; }
