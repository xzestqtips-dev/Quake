/* cs16q: animation state machine for studio models (viewmodels mostly).
 * No engine dependencies, so it is covered by tests/studio_test.c.
 *
 * What it does on top of "play sequence N":
 *   - knows which sequences are the draw / idle / fire / reload / holster ones (from their labels)
 *   - states: DRAW -> IDLE, IDLE (loops), FIRE -> IDLE, RELOAD -> IDLE, HOLSTER -> HOLSTERED,
 *     CUSTOM (any other sequence: plays once then returns to idle, or loops if the sequence loops)
 *   - an "unsilenced" set: sequences whose label contains "unsil" (idle_unsil, shoot1_unsil, ...) replace the plain ones
 *     while Studio_AnimSetUnsil is on (CS 1.6 USP / M4A1: the plain sequences are the silenced ones); a missing one falls back
 *   - named one-shot sequences (silencer on / off, shotgun start / insert / finish): Studio_AnimPlayRole
 *   - a rule table decides what each input may interrupt (no firing while drawing or reloading,
 *     a weapon switch cancels anything, ...); an input that is only too early is kept briefly
 *     and replayed when the current state ends
 *   - crossfades between sequences by snapshotting the pose at the moment of the switch, so
 *     interrupting a crossfade does not pop
 *   - model events (muzzle flash, sounds) are delivered once each, in order, to a callback
 *
 * Time is absolute seconds (cl.time). Call Studio_AnimUpdate / Studio_AnimMatrices with a
 * non-decreasing clock; a clock that jumps back (new map) keeps the current state and elapsed time.
 * Not reentrant: pose building uses static scratch, and the event callback must not call back in. */
#ifndef CS16Q_STUDIO_ANIM_H
#define CS16Q_STUDIO_ANIM_H

#include "studio.h"

#define STUDIO_ANIM_MAXFIRE   8
#define STUDIO_ANIM_DEFER     0.25f   /* seconds an early input is remembered */

typedef enum {
	SA_NONE = 0,     /* nothing played yet */
	SA_DRAW,
	SA_IDLE,
	SA_FIRE,
	SA_RELOAD,
	SA_HOLSTER,
	SA_HOLSTERED,    /* holster finished (or the model has none): weapon is down, nothing to draw */
	SA_CUSTOM,
	SA_NUMSTATES
} studio_state_t;

/* inputs from the game side */
typedef enum { STRIG_DRAW = 0, STRIG_FIRE, STRIG_RELOAD, STRIG_HOLSTER, STRIG_NUM } studio_trigger_t;

typedef enum {
	STRIG_REJECTED = 0,   /* not allowed in this state (or the model has no such sequence) */
	STRIG_ACCEPTED,       /* transition happened now */
	STRIG_DEFERRED        /* too early: replayed when the current state ends, if still fresh */
} studio_trigresult_t;

/* one-shot sequences looked up by label; they play once as SA_CUSTOM and return to idle */
typedef enum { SROLE_ATTACH = 0, SROLE_DETACH, SROLE_SHELL_START, SROLE_SHELL_INSERT, SROLE_SHELL_END, SROLE_NUM } studio_role_t;

/* which sequence plays which role; -1 = model has none */
typedef struct {
	int idle, draw, reload, holster;
	int fire[STUDIO_ANIM_MAXFIRE]; int numfire;
	int role[SROLE_NUM];
} studio_animset_t;

/* Called once per event as the animation passes it. event is the model's event number
 * (5001 muzzle flash, 5004 sound, ...), options the event's string. */
typedef void (*studio_event_fn) (void *user, int event, const char *options);

typedef struct studio_anim_s {
	const studio_t *s;
	studio_animset_t set;      /* the one in use */
	studio_animset_t sets[2];  /* [0] plain labels, [1] "unsil" labels with fallbacks to [0] */
	int unsil;

	studio_state_t state;
	int seq;
	float start;               /* time the current sequence started */
	float now;                 /* time of the last update */
	float prev_frame;          /* events have been delivered up to this frame; -1 = none yet */

	int fading;                /* crossfading from snap into the current sequence */
	float fade_start, fade_len;
	float fade_scale;          /* multiplies every fade time; 0 turns crossfades off */
	studio_pose_t snap;

	int deferred;              /* STRIG_x + 1, or 0 */
	float deferred_time;
	int lastfire;              /* index into set.fire of the previous shot, -1 = none */
	unsigned int rng;
	int busy;                  /* inside the event callback */

	unsigned char blend[2], ctl[4], mouth;   /* passed to the pose sampler (ctl starts neutral, 127) */

	studio_event_fn event_fn;
	void *user;
} studio_anim_t;

/* Reset *a for model s (must be validated, with its bone tree built). */
void Studio_AnimInit (studio_anim_t *a, const studio_t *s);
void Studio_AnimSetEventHandler (studio_anim_t *a, studio_event_fn fn, void *user);
void Studio_AnimSetSeed (studio_anim_t *a, unsigned int seed);

/* Find the draw/idle/fire/reload/holster sequences of a model by label. Labels containing "unsil" are left out. */
void Studio_AnimClassify (const studio_t *s, studio_animset_t *set);
/* The same for the "unsil" labels only; fields the model has no unsil sequence for stay -1 / numfire 0. */
void Studio_AnimClassifyUnsil (const studio_t *s, studio_animset_t *set);

/* Use the unsilenced sequences (1) or the plain ones (0) from the next transition on. An idle that is playing is swapped at once.
 * Models without unsil sequences ignore this. */
void Studio_AnimSetUnsil (studio_anim_t *a, int on);

/* Play a named one-shot sequence now. STRIG_REJECTED if the model has none or the weapon is not drawn. */
studio_trigresult_t Studio_AnimPlayRole (studio_anim_t *a, studio_role_t role, float now);

/* Advance the clock: delivers events, finishes sequences, runs the automatic transitions. */
void Studio_AnimUpdate (studio_anim_t *a, float now);

/* Input from the game. Updates to `now` first. */
studio_trigresult_t Studio_AnimTrigger (studio_anim_t *a, studio_trigger_t trig, float now);

/* The game picked a sequence (e.g. a QuakeC weaponframe): play it, whatever state we are in, as
 * the state that sequence belongs to (a fire sequence becomes FIRE and returns to idle, ...). */
void Studio_AnimPlaySeq (studio_anim_t *a, int seq, float now);

/* Play the current sequence again from its start (refire of the same sequence). */
void Studio_AnimRestart (studio_anim_t *a, float now);

/* Current frame of the current sequence (0..numframes-1), as of `now`. */
float Studio_AnimFrame (const studio_anim_t *a, float now);
/* Local pose at `now` (crossfade included). Call Studio_AnimUpdate(now) first. */
void Studio_AnimPose (const studio_anim_t *a, float now, studio_pose_t *out);
/* Update + pose + matrices in one go. */
void Studio_AnimMatrices (studio_anim_t *a, float now, float out[STUDIO_MAXBONES][3][4]);

/* 1 when the weapon is down and there is nothing to draw. */
int Studio_AnimHidden (const studio_anim_t *a);
const char *Studio_AnimStateName (studio_state_t st);

#endif
