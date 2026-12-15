/*
 * pm_cs.h - GoldSrc / Counter-Strike 1.6 player movement ("pm_shared"), C port.
 *
 * Ported from ReGameDLL_CS (regamedll/pm_shared/pm_shared.cpp, MIT licensed; originally Valve's Half-Life SDK).
 * Stock CS 1.6 behaviour: the REGAMEDLL_ADD / _FIXES / _API variants are not compiled in.
 * Kept: friction, accelerate, air-accelerate, walk/air/water move, step-up, fly move (clip planes), gravity,
 *       jump (incl. anti-bunnyhop), duck/unduck, ladder, water jump, stuck recovery, fall detection, toss/bounce, noclip.
 * Dropped: texture-type / footstep sounds, spectator movement, debug drawing.
 *
 * No engine dependencies: the engine fills a playermove_t, provides the trace callbacks, calls PM_Move().
 * Only plain float arrays are used so this header can be included next to Quake's own vec3_t / trace_t.
 */
#ifndef PM_CS_H
#define PM_CS_H

#define PM_MAX_PHYSENTS   64
#define PM_MAX_MOVEENTS   16
#define PM_MAX_TOUCH      32

/* GoldSrc button bits (usercmd.buttons) */
#define PM_IN_ATTACK    (1<<0)
#define PM_IN_JUMP      (1<<1)
#define PM_IN_DUCK      (1<<2)
#define PM_IN_FORWARD   (1<<3)
#define PM_IN_BACK      (1<<4)
#define PM_IN_USE       (1<<5)
#define PM_IN_LEFT      (1<<7)
#define PM_IN_RIGHT     (1<<8)
#define PM_IN_MOVELEFT  (1<<9)
#define PM_IN_MOVERIGHT (1<<10)

/* entity flags the movement code reads/writes; ONGROUND and WATERJUMP match Quake's values */
#define PM_FL_ONGROUND   (1<<9)
#define PM_FL_WATERJUMP  (1<<11)
#define PM_FL_FROZEN     (1<<12)
#define PM_FL_DUCKING    (1<<14)
#define PM_FL_ONTRAIN    (1<<20)

/* view heights (view_ofs[2]) */
#define PM_VEC_VIEW       17
#define PM_VEC_DUCK_VIEW  12

/* hulls in playermove_t.player_mins / player_maxs */
#define PM_HULL_STAND  0
#define PM_HULL_DUCK   1
#define PM_HULL_POINT  2

typedef struct { float normal[3]; float dist; } pmplane_t;

typedef struct pmtrace_s
{
	int       allsolid;       /* if true, plane is not valid */
	int       startsolid;     /* if true, the initial point was in a solid area */
	int       inopen, inwater;
	float     fraction;       /* time completed, 1.0 = didn't hit anything */
	float     endpos[3];      /* final position */
	pmplane_t plane;          /* surface normal at impact */
	int       ent;            /* entity at impact, index into physents[] (-1 = none) */
	float     deltavelocity[3];
	int       hitgroup;
} pmtrace_t;

typedef struct physent_s
{
	int   info;               /* engine's identifier (edict number) */
	int   player;
	float origin[3];
	float mins[3], maxs[3];
	float angles[3];
	int   solid;
	int   movetype;
	int   model;              /* non-zero when the entity is a brush model (ladders) */
} physent_t;

typedef struct pm_cmd_s
{
	int   msec;               /* milliseconds this command covers */
	float viewangles[3];
	float forwardmove, sidemove, upmove;
	int   buttons;            /* PM_IN_* */
	int   impulse;
} pm_cmd_t;

typedef struct movevars_s
{
	float gravity;            /* sv_gravity */
	float stopspeed;          /* sv_stopspeed */
	float maxspeed;           /* sv_maxspeed */
	float spectatormaxspeed;
	float accelerate;         /* sv_accelerate */
	float airaccelerate;      /* sv_airaccelerate */
	float wateraccelerate;    /* sv_wateraccelerate */
	float friction;           /* sv_friction */
	float edgefriction;       /* sv_edgefriction */
	float waterfriction;      /* sv_waterfriction */
	float entgravity;
	float bounce;             /* sv_bounce */
	float stepsize;           /* sv_stepsize */
	float maxvelocity;        /* sv_maxvelocity */
	int   footsteps;
	float rollangle, rollspeed;
} movevars_t;

typedef struct playermove_s
{
	int   player_index;
	int   server;                     /* 1 = server side */
	int   multiplayer;
	float time;
	float frametime;
	float forward[3], right[3], up[3];
	float origin[3];
	float angles[3];
	float oldangles[3];
	float velocity[3];
	float movedir[3];
	float basevelocity[3];
	float view_ofs[3];
	float flDuckTime;
	int   bInDuck;
	int   flTimeStepSound;
	int   iStepLeft;
	float flFallVelocity;
	float punchangle[3];
	float flSwimTime;
	float flNextPrimaryAttack;
	int   effects;
	int   flags;
	int   usehull;                    /* PM_HULL_* */
	float gravity;                    /* per-entity gravity multiplier (1.0) */
	float friction;                   /* per-entity friction multiplier (1.0) */
	int   oldbuttons;
	float waterjumptime;
	int   dead;
	int   deadflag;
	int   spectator;
	int   movetype;
	int   onground;                   /* -1 = in air, else physent index */
	int   waterlevel;
	int   watertype;
	int   oldwaterlevel;
	float maxspeed;
	float clientmaxspeed;
	int   iuser1, iuser2, iuser3, iuser4;
	float fuser1, fuser2, fuser3, fuser4;
	float vuser1[3], vuser2[3], vuser3[3], vuser4[3];

	int       numphysent;
	physent_t physents[PM_MAX_PHYSENTS];
	int       nummoveent;             /* ladders */
	physent_t moveents[PM_MAX_MOVEENTS];
	pm_cmd_t  cmd;
	int       numtouch;
	pmtrace_t touchindex[PM_MAX_TOUCH];
	movevars_t *movevars;
	float player_mins[4][3];
	float player_maxs[4][3];

	/* engine callbacks (see sv_pm.c).  Traces use the hull selected by usehull. */
	void      (*Con_DPrintf)(char *fmt, ...);
	void      (*Con_Printf)(char *fmt, ...);
	int       (*PM_TestPlayerPosition)(float *pos, pmtrace_t *ptrace);        /* physent index hit, or -1 */
	int       (*PM_PointContents)(float *p, int *truecontents);
	int       (*PM_TruePointContents)(float *p);
	pmtrace_t (*PM_PlayerTrace)(float *start, float *end, int traceFlags, int ignore_pe);
	void      (*PM_StuckTouch)(int hitent, pmtrace_t *ptraceresult);
	int       (*RandomLong)(int lo, int hi);
	void      (*PM_PlaySound)(int channel, const char *sample, float volume, float attenuation, int flags, int pitch);
	/* ladder support (brush models with CONTENTS_LADDER, GoldSrc BSP30); optional, may be NULL */
	int       (*PM_LadderTest)(physent_t *pe, float *origin);                  /* 1 if origin is inside the ladder volume */
	void      (*PM_GetModelBounds)(physent_t *pe, float *mins, float *maxs);   /* absolute bounds of the ladder model */
	float     (*PM_TraceModel)(physent_t *pe, float *start, float *end, pmtrace_t *trace);
} playermove_t;


/* CS 1.6 weapon ids (ReGameDLL WeaponIdType) */
enum
{
	PM_CSW_NONE, PM_CSW_P228, PM_CSW_GLOCK, PM_CSW_SCOUT, PM_CSW_HEGRENADE, PM_CSW_XM1014, PM_CSW_C4,
	PM_CSW_MAC10, PM_CSW_AUG, PM_CSW_SMOKEGRENADE, PM_CSW_ELITE, PM_CSW_FIVESEVEN, PM_CSW_UMP45,
	PM_CSW_SG550, PM_CSW_GALIL, PM_CSW_FAMAS, PM_CSW_USP, PM_CSW_GLOCK18, PM_CSW_AWP, PM_CSW_MP5N,
	PM_CSW_M249, PM_CSW_M3, PM_CSW_M4A1, PM_CSW_TMP, PM_CSW_G3SG1, PM_CSW_FLASHBANG, PM_CSW_DEAGLE,
	PM_CSW_SG552, PM_CSW_AK47, PM_CSW_KNIFE, PM_CSW_P90,
	PM_CSW_COUNT
};

/* Max player speed while holding a CS weapon (ReGameDLL GetMaxSpeed()): what the game sets as pev->maxspeed and
 * the engine passes in as playermove_t.clientmaxspeed.  zoomed: scope / zoom FOV active (scout, awp, g3sg1,
 * sg550, sg552).  shielded: carrying a shield (knife and grenades only).  Returns 0 for an unknown weapon
 * (= no weapon limit; sv_maxspeed still applies). */
float PM_CSWeaponMaxSpeed(int weapon, int zoomed, int shielded);

/* Fills the stock CS 1.6 hull sizes (stand 72, duck 36, point) into pm->player_mins/maxs. */
void PM_SetDefaultHulls(playermove_t *pm);
/* Fills movevars with CS 1.6 defaults (sv_gravity 800, accelerate 5, airaccelerate 10, ...). */
void PM_SetDefaultMovevars(movevars_t *mv);
/* One-time init (builds the stuck-recovery offset table). */
void PM_Init(playermove_t *pm);
/* Runs one movement command: reads/writes pm->origin, velocity, flags, onground, ... */
void PM_Move(playermove_t *pm, int server);

extern int pm_onladder;

#endif
