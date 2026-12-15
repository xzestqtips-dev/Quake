/*
 * sv_pm.c - glue between Quake's server (edict_t / SV_Move) and the CS 1.6 player movement in pm_cs.c.
 *
 * SV_CSMoveWanted()  true when the CS movement should drive this player this frame
 * SV_CSMove()        runs one movement step (called from SV_ClientThink, replaces SV_AirMove/SV_WaterMove)
 * SV_CSMoveConsume() tells SV_Physics_Client that the move already happened (skip Quake's own integration)
 *
 * Cvar cs_move 0 switches back to stock Quake movement.
 */
#include "quakedef.h"
#include "pm_cs.h"

cvar_t	cs_move            = {"cs_move", "1"};
cvar_t	sv_airaccelerate   = {"sv_airaccelerate", "10"};
cvar_t	sv_wateraccelerate = {"sv_wateraccelerate", "10"};
cvar_t	sv_waterfriction   = {"sv_waterfriction", "1"};
cvar_t	sv_stepsize        = {"sv_stepsize", "18"};
cvar_t	cs_weaponspeed     = {"cs_weaponspeed", "1"};	// 1: Quake weapons slow you like their CS stand-ins (only when progs has no .maxspeed)

extern	cvar_t	sv_gravity, sv_friction, sv_edgefriction, sv_stopspeed, sv_maxspeed, sv_accelerate, sv_maxvelocity;
void SV_Impact (edict_t *e1, edict_t *e2);
void SV_CSWeaponInit (void);
float SV_CSWeaponMaxSpeed (int clientnum);

typedef struct
{
	int		init;
	double	lasttime;
	float	flDuckTime;
	int		bInDuck;
	int		oldbuttons;
	float	flFallVelocity;
	float	waterjumptime;
	float	flSwimTime;
	int		flTimeStepSound;
	int		iStepLeft;
	vec3_t	movedir;
	vec3_t	view_ofs;
	qboolean	moved;		// SV_CSMove ran this frame; cleared by SV_CSMoveConsume
} pmstate_t;

static pmstate_t	pmstate[MAX_SCOREBOARD];
static playermove_t	pm;
static movevars_t	mv;
static qboolean		pm_ready;
static edict_t		*pm_ent;
static edict_t		*slot_ent[PM_MAX_PHYSENTS];

/*
==================
physent slots: pm traces return an index into pm.physents[], entry 0 is the world
==================
*/
static int PMG_SlotFor (edict_t *e)
{
	int			i;
	physent_t	*pe;

	if (!e || e == sv.edicts)
		return 0;
	for (i = 1; i < pm.numphysent; i++)
		if (slot_ent[i] == e)
			return i;
	if (pm.numphysent >= PM_MAX_PHYSENTS)
		return 0;		// table full: treat as world

	i = pm.numphysent++;
	slot_ent[i] = e;
	pe = &pm.physents[i];
	memset (pe, 0, sizeof(*pe));
	pe->info = NUM_FOR_EDICT (e);
	pe->player = ((int)e->v.flags & FL_CLIENT) ? 1 : 0;
	VectorCopy (e->v.origin, pe->origin);
	VectorCopy (e->v.mins, pe->mins);
	VectorCopy (e->v.maxs, pe->maxs);
	VectorCopy (e->v.angles, pe->angles);
	pe->solid = (int)e->v.solid;
	pe->movetype = (int)e->v.movetype;
	return i;
}

static pmtrace_t PMG_Convert (trace_t *t)
{
	pmtrace_t	r;

	memset (&r, 0, sizeof(r));
	r.allsolid = t->allsolid;
	r.startsolid = t->startsolid;
	r.inopen = t->inopen;
	r.inwater = t->inwater;
	r.fraction = t->fraction;
	VectorCopy (t->endpos, r.endpos);
	VectorCopy (t->plane.normal, r.plane.normal);
	r.plane.dist = t->plane.dist;
	r.ent = t->ent ? PMG_SlotFor (t->ent) : -1;
	return r;
}

static pmtrace_t PMG_PlayerTrace (float *start, float *end, int traceFlags, int ignore_pe)
{
	trace_t	t = SV_Move (start, pm.player_mins[pm.usehull], pm.player_maxs[pm.usehull], end, MOVE_NORMAL, pm_ent);
	return PMG_Convert (&t);
}

static int PMG_TestPlayerPosition (float *pos, pmtrace_t *ptrace)
{
	trace_t		t;
	pmtrace_t	r;

	t = SV_Move (pos, pm.player_mins[pm.usehull], pm.player_maxs[pm.usehull], pos, MOVE_NORMAL, pm_ent);
	r = PMG_Convert (&t);
	if (ptrace)
		*ptrace = r;
	if (t.startsolid)
		return t.ent ? PMG_SlotFor (t.ent) : 0;
	return -1;
}

static int PMG_PointContents (float *p, int *truecontents)
{
	int c = SV_PointContents (p);
	if (truecontents)
		*truecontents = c;
	return c;
}

static int PMG_TruePointContents (float *p)
{
	return SV_PointContents (p);
}

static void PMG_StuckTouch (int hitent, pmtrace_t *ptraceresult)
{
}

static int PMG_RandomLong (int lo, int hi)
{
	if (hi <= lo)
		return lo;
	return lo + (rand () % (hi - lo + 1));
}

/*
==================
Quake flag bits that GoldSrc uses for something else.  FL_JUMPRELEASED (4096, Quake's jump debounce, set by
PlayerPreThink every frame jump is not held) is GoldSrc's FL_FROZEN, which pm_cs.c reads as "ignore all input".
Quake's 1<<20 (archive override) is GoldSrc's FL_ONTRAIN.  They are kept out of pm.flags and put back afterwards.
==================
*/
#define SVPM_FOREIGN_FLAGS	(FL_JUMPRELEASED | (1<<20))

/*
==================
Per-player max speed.  CS stores it in pev->maxspeed, set by the game from the weapon in hand (and 1 while frozen).
If the loaded progs.dat declares a float field .maxspeed the game decides: > 0 is the limit, 0 means only
sv_maxspeed applies.  Without that field (stock progs) the Quake weapon is mapped to a CS weapon of similar weight,
which is a stand-in until the game code exists; cs_weaponspeed 0 turns that off.
==================
*/
static int pm_maxspeed_ofs = -1;

void SV_CSProgsLoaded (void)
{
	ddef_t	*d;

	pm_maxspeed_ofs = -1;
	d = ED_FindField ("maxspeed");
	if (d && (d->type & ~DEF_SAVEGLOBAL) == ev_float)
		pm_maxspeed_ofs = d->ofs;
}

static float SV_CSMaxSpeed (edict_t *ent)
{
	int		w, csw;
	float	v;

	if (pm_maxspeed_ofs >= 0)
	{
		v = ((float *)&ent->v)[pm_maxspeed_ofs];
		return (v > 0) ? v : 0;
	}
	// the CS weapon in hand (sv_wpn.c), if CS weapons drive this player
	v = SV_CSWeaponMaxSpeed (NUM_FOR_EDICT (ent) - 1);
	if (v >= 0)
		return v;

	if (!cs_weaponspeed.value)
		return 0;

	w = (int)ent->v.weapon;
	switch (w)
	{
	case IT_AXE:				csw = PM_CSW_KNIFE;		break;	// 250
	case IT_SHOTGUN:			csw = PM_CSW_M3;			break;	// 230
	case IT_SUPER_SHOTGUN:		csw = PM_CSW_XM1014;	break;	// 240
	case IT_NAILGUN:			csw = PM_CSW_MP5N;		break;	// 250
	case IT_SUPER_NAILGUN:		csw = PM_CSW_M249;		break;	// 220
	case IT_GRENADE_LAUNCHER:	csw = PM_CSW_GALIL;		break;	// 240
	case IT_ROCKET_LAUNCHER:	csw = PM_CSW_SG550;		break;	// 210
	case IT_LIGHTNING:			csw = PM_CSW_AK47;		break;	// 221
	default:					return 0;
	}
	return PM_CSWeaponMaxSpeed (csw, 0, 0);
}

qboolean SV_CSMoveActive (int clientnum)
{
	if (clientnum < 1 || clientnum > MAX_SCOREBOARD)
		return false;
	return pmstate[clientnum-1].moved;
}

void SV_CSInit (void)
{
	Cvar_RegisterVariable (&cs_move);
	Cvar_RegisterVariable (&sv_airaccelerate);
	Cvar_RegisterVariable (&sv_wateraccelerate);
	Cvar_RegisterVariable (&sv_waterfriction);
	Cvar_RegisterVariable (&sv_stepsize);
	Cvar_RegisterVariable (&cs_weaponspeed);
	SV_CSWeaponInit ();
}

static void PMG_Setup (void)
{
	memset (&pm, 0, sizeof(pm));
	PM_SetDefaultHulls (&pm);
	PM_SetDefaultMovevars (&mv);
	pm.movevars = &mv;
	pm.Con_DPrintf = Con_DPrintf;
	pm.Con_Printf = Con_Printf;
	pm.PM_PlayerTrace = PMG_PlayerTrace;
	pm.PM_TestPlayerPosition = PMG_TestPlayerPosition;
	pm.PM_PointContents = PMG_PointContents;
	pm.PM_TruePointContents = PMG_TruePointContents;
	pm.PM_StuckTouch = PMG_StuckTouch;
	pm.RandomLong = PMG_RandomLong;
	PM_Init (&pm);
	pm_ready = true;
}

qboolean SV_CSMoveWanted (edict_t *ent)
{
	int mt;

	if (!cs_move.value || !sv.worldmodel)
		return false;
	if (ent->v.health <= 0)
		return false;
	mt = (int)ent->v.movetype;
	return mt == MOVETYPE_WALK || mt == MOVETYPE_FLY || mt == MOVETYPE_NOCLIP;
}

qboolean SV_CSMoveConsume (int clientnum)
{
	qboolean m;

	if (clientnum < 1 || clientnum > MAX_SCOREBOARD)
		return false;
	m = pmstate[clientnum-1].moved;
	pmstate[clientnum-1].moved = false;
	return m;
}

void SV_CSMove (edict_t *ent, usercmd_t *ucmd, int clientnum)
{
	pmstate_t	*st;
	int			i, buttons, oldflags;
	edict_t		*ground;

	if (clientnum < 0 || clientnum >= MAX_SCOREBOARD)
		return;
	if (!pm_ready)
		PMG_Setup ();

	st = &pmstate[clientnum];
	pm_ent = ent;

	// a gap in movement (new map, respawn, spawn into level) resets the persistent state
	if (!st->init || sv.time - st->lasttime > 0.5)
	{
		memset (st, 0, sizeof(*st));
		st->init = true;
		st->bInDuck = ((int)ent->v.flags & PM_FL_DUCKING) != 0;
		st->view_ofs[2] = st->bInDuck ? PM_VEC_DUCK_VIEW : PM_VEC_VIEW;
	}

	// movevars from cvars
	mv.gravity = sv_gravity.value;
	mv.stopspeed = sv_stopspeed.value;
	mv.maxspeed = sv_maxspeed.value;
	mv.accelerate = sv_accelerate.value;
	mv.airaccelerate = sv_airaccelerate.value;
	mv.wateraccelerate = sv_wateraccelerate.value;
	mv.friction = sv_friction.value;
	mv.edgefriction = sv_edgefriction.value;
	mv.waterfriction = sv_waterfriction.value;
	mv.stepsize = sv_stepsize.value;
	mv.maxvelocity = sv_maxvelocity.value;

	// per-frame state
	pm.player_index = clientnum;
	pm.server = 1;
	pm.multiplayer = svs.maxclients > 1;
	pm.time = sv.time;
	pm.frametime = host_frametime;
	VectorCopy (ent->v.origin, pm.origin);
	VectorCopy (ent->v.velocity, pm.velocity);
	VectorCopy (ent->v.v_angle, pm.angles);
	VectorCopy (ent->v.v_angle, pm.oldangles);
	VectorCopy (ent->v.punchangle, pm.punchangle);
	VectorClear (pm.basevelocity);
	VectorCopy (st->movedir, pm.movedir);
	VectorCopy (st->view_ofs, pm.view_ofs);
	pm.flDuckTime = st->flDuckTime;
	pm.bInDuck = st->bInDuck;
	pm.oldbuttons = st->oldbuttons;
	pm.flFallVelocity = st->flFallVelocity;
	pm.waterjumptime = st->waterjumptime;
	pm.flSwimTime = st->flSwimTime;
	pm.flTimeStepSound = st->flTimeStepSound;
	pm.iStepLeft = st->iStepLeft;
	oldflags = (int)ent->v.flags;
	pm.flags = oldflags & ~SVPM_FOREIGN_FLAGS;
	pm.usehull = (pm.flags & PM_FL_DUCKING) ? PM_HULL_DUCK : PM_HULL_STAND;
	pm.gravity = 1.0f;
	pm.friction = 1.0f;
	pm.dead = 0;
	pm.deadflag = 0;
	pm.spectator = 0;
	pm.movetype = (int)ent->v.movetype;
	pm.waterlevel = (int)ent->v.waterlevel;
	pm.watertype = (int)ent->v.watertype;
	pm.maxspeed = mv.maxspeed;				// sv_maxspeed
	pm.clientmaxspeed = SV_CSMaxSpeed (ent);	// weapon limit (0 = none); pm_cs.c takes the smaller
	pm.effects = 0;
	pm.numtouch = 0;
	pm.nummoveent = 0;

	// physents: slot 0 is always the world
	pm.numphysent = 1;
	memset (&pm.physents[0], 0, sizeof(pm.physents[0]));
	slot_ent[0] = sv.edicts;
	pm.physents[0].solid = SOLID_BSP;

	// where we think we stand
	pm.onground = -1;
	if (pm.flags & PM_FL_ONGROUND)
	{
		ground = PROG_TO_EDICT (ent->v.groundentity);
		pm.onground = (ground && ground != ent) ? PMG_SlotFor (ground) : 0;
	}

	// command
	buttons = 0;
	if (ent->v.button0) buttons |= PM_IN_ATTACK;
	if (ent->v.button2) buttons |= PM_IN_JUMP;
	if (ent->v.button1) buttons |= PM_IN_DUCK;
	if (ucmd->forwardmove > 0) buttons |= PM_IN_FORWARD;
	if (ucmd->forwardmove < 0) buttons |= PM_IN_BACK;
	if (ucmd->sidemove > 0) buttons |= PM_IN_MOVERIGHT;
	if (ucmd->sidemove < 0) buttons |= PM_IN_MOVELEFT;
	pm.cmd.msec = (int)(host_frametime * 1000.0 + 0.5);
	if (pm.cmd.msec < 1) pm.cmd.msec = 1;
	if (pm.cmd.msec > 100) pm.cmd.msec = 100;
	VectorCopy (ent->v.v_angle, pm.cmd.viewangles);
	pm.cmd.forwardmove = ucmd->forwardmove;
	pm.cmd.sidemove = ucmd->sidemove;
	pm.cmd.upmove = ucmd->upmove;
	pm.cmd.buttons = buttons;
	pm.cmd.impulse = (int)ent->v.impulse;

	PM_Move (&pm, 1);

	// ---- write back ----
	VectorCopy (pm.origin, ent->v.origin);
	VectorCopy (pm.velocity, ent->v.velocity);
	VectorCopy (pm.punchangle, ent->v.punchangle);
	VectorCopy (pm.view_ofs, ent->v.view_ofs);
	ent->v.flags = (float)((pm.flags & ~SVPM_FOREIGN_FLAGS) | (oldflags & SVPM_FOREIGN_FLAGS));
	ent->v.waterlevel = (float)pm.waterlevel;
	ent->v.watertype = (float)pm.watertype;
	if (pm.onground >= 0 && pm.onground < pm.numphysent)
		ent->v.groundentity = EDICT_TO_PROG (slot_ent[pm.onground]);
	else
		ent->v.groundentity = 0;

	// the collision box follows ducking
	VectorCopy (pm.player_mins[pm.usehull], ent->v.mins);
	VectorCopy (pm.player_maxs[pm.usehull], ent->v.maxs);
	VectorSubtract (ent->v.maxs, ent->v.mins, ent->v.size);

	// persistent state
	st->flDuckTime = pm.flDuckTime;
	st->bInDuck = pm.bInDuck;
	st->oldbuttons = buttons;
	st->flFallVelocity = pm.flFallVelocity;
	st->waterjumptime = pm.waterjumptime;
	st->flSwimTime = pm.flSwimTime;
	st->flTimeStepSound = pm.flTimeStepSound;
	st->iStepLeft = pm.iStepLeft;
	VectorCopy (pm.movedir, st->movedir);
	VectorCopy (pm.view_ofs, st->view_ofs);
	st->lasttime = sv.time;
	st->moved = true;

	// let touched entities (pickups, buttons, monsters) react
	for (i = 0; i < pm.numtouch; i++)
	{
		int slot = pm.touchindex[i].ent;
		if (slot > 0 && slot < pm.numphysent && slot_ent[slot] && !slot_ent[slot]->free)
			SV_Impact (ent, slot_ent[slot]);
	}
}
