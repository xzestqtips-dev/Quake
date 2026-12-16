/*
 * wpn_cs.h - Counter-Strike 1.6 weapon logic: weapon table, fire/reload timing, accuracy and spread,
 *            range falloff, hitgroup and armor damage, wall penetration.
 *
 * Values follow stock CS 1.6 (ReGameDLL_CS weapon classes / CSWeaponInfo). They are written from the
 * published stock numbers and should be checked against regamedll/dlls/wpn_shared before release.
 * Not ported: shields, grenades, C4, silencer/burst/zoom toggles other than scope, buy system.
 *
 * No engine dependencies. The game code owns a wpn_player_t per player, calls Wpn_PrimaryAttack /
 * Wpn_Reload / Wpn_Think with the server time, and applies the returned shots through its own traces,
 * using Wpn_Damage() for each hit.
 */
#ifndef WPN_CS_H
#define WPN_CS_H

/* same ids as PM_CSW_* in pm_cs.h (CS 1.6 weapon ids) */
#define WPN_NONE      0
#define WPN_P228      1
#define WPN_SCOUT     3
#define WPN_XM1014    5
#define WPN_MAC10     7
#define WPN_AUG       8
#define WPN_ELITE     10
#define WPN_FIVESEVEN 11
#define WPN_UMP45     12
#define WPN_SG550     13
#define WPN_GALIL     14
#define WPN_FAMAS     15
#define WPN_USP       16
#define WPN_GLOCK18   17
#define WPN_AWP       18
#define WPN_MP5N      19
#define WPN_M249      20
#define WPN_M3        21
#define WPN_M4A1      22
#define WPN_TMP       23
#define WPN_G3SG1     24
#define WPN_DEAGLE    26
#define WPN_SG552     27
#define WPN_AK47      28
#define WPN_KNIFE     29
#define WPN_P90       30
#define WPN_MAXID     31

/* hit groups, as in GoldSrc */
#define HITGROUP_GENERIC  0
#define HITGROUP_HEAD     1
#define HITGROUP_CHEST    2
#define HITGROUP_STOMACH  3
#define HITGROUP_LEFTARM  4
#define HITGROUP_RIGHTARM 5
#define HITGROUP_LEFTLEG  6
#define HITGROUP_RIGHTLEG 7

/* ammo types (index into wpn_player_t.ammo) */
#define AMMO_NONE      0
#define AMMO_338MAG    1
#define AMMO_762NATO   2
#define AMMO_556NATOBOX 3
#define AMMO_556NATO   4
#define AMMO_BUCKSHOT  5
#define AMMO_45ACP     6
#define AMMO_57MM      7
#define AMMO_50AE      8
#define AMMO_357SIG    9
#define AMMO_9MM       10
#define AMMO_MAXTYPES  11

/* wall penetration "power" of the bullet types (stock: 338mag 45, 762 39, 556box 35, 556 35, 45acp 15, 57mm 30, 50ae 30, 357sig 25, 9mm 21) */
typedef struct wpn_def_s
{
	int         id;
	const char *name;          /* "weapon_ak47" */
	int         ammotype;
	int         clipsize;      /* 0 = no ammo (knife) */
	int         maxammo;       /* reserve ammo */
	int         automatic;     /* holding fire keeps shooting */
	int         pellets;       /* 1, or shotgun pellet count */
	float       damage;
	float       armorratio;
	float       rangemod;      /* damage multiplier per 500 units */
	float       firedelay;     /* seconds between shots */
	float       reloadtime;
	float       drawtime;
	float       maxspeed;      /* unscoped */
	float       scopedspeed;   /* 0 = no scope */
	int         penetration;   /* 0 none, 1..3 */
	float       range;         /* trace length */
	/* spread = base[state] + k[state] * accuracy; states: air, move, stand, duck */
	float       sp_air_base, sp_air_k;
	float       sp_move_base, sp_move_k;
	float       sp_stand_base, sp_stand_k;
	float       sp_duck_base, sp_duck_k;
	float       acc_div;       /* accuracy = shots^3 / acc_div + acc_base, capped */
	float       acc_base, acc_max;
	float       kick;          /* view punch (degrees) per shot at full accuracy */
} wpn_def_t;

typedef struct wpn_player_s
{
	int   weapon;                      /* current WPN_ id */
	int   clip[WPN_MAXID];             /* rounds in each weapon's magazine */
	int   has[WPN_MAXID];
	int   ammo[AMMO_MAXTYPES];         /* reserve */
	float nextattack;                  /* server time: earliest next shot */
	float reloaddone;                  /* server time when the running reload ends, 0 = none */
	float lastfire;                    /* server time of last shot */
	int   shotsfired;                  /* resets after a pause */
	float accuracy;                    /* current accuracy factor */
	int   scoped;                      /* 0 none, 1 first zoom, 2 second zoom */
	int   firedown;                    /* attack held on the previous call (semi-auto lockout) */
	float punch[2];                    /* view punch pitch, yaw produced by the last shot */
	int   mode[WPN_MAXID];             /* WPN_MODE_ bits per weapon (silencer on, burst on) */
	int   shell;                       /* shotgun reload phase: 0 none, 1 start, 2 inserting, 3 ending */
	float shellnext;                   /* server time the current shell phase ends */
	int   burstleft;                   /* shots still to come in the running burst */
	float burstnext;                   /* server time of the next burst shot */
	unsigned int events;               /* WPN_EV_ bits for the game to turn into animations; it clears the ones it handled */
} wpn_player_t;

#define WPN_MODE_SILENCED  1           /* USP, M4A1 */
#define WPN_MODE_BURST     2           /* Glock 18, FAMAS */

#define WPN_EV_ATTACH        1         /* silencer screwed on */
#define WPN_EV_DETACH        2
#define WPN_EV_SHELL_START   4         /* shotgun reload: start, one shell in, finished */
#define WPN_EV_SHELL_INSERT  8
#define WPN_EV_SHELL_END     16

/* what a shot produces: aim directions (unit vectors) for the game to trace */
#define WPN_MAXPELLETS 9
typedef struct wpn_shot_s
{
	int   count;
	float dir[WPN_MAXPELLETS][3];
	float spread;
	float dmgscale;                    /* damage factor of the weapon's current mode (silenced USP 30/34), 1.0 otherwise */
} wpn_shot_t;

typedef struct wpn_input_s
{
	float forward[3], right[3], up[3];  /* view basis */
	float speed2d;                      /* horizontal speed */
	int   onground, ducking;
	int   attack;                       /* attack button down */
} wpn_input_t;

/* returns the weapon table entry, NULL for unknown ids */
const wpn_def_t *Wpn_Def(int id);
const wpn_def_t *Wpn_DefByName(const char *name);

/* deterministic RNG the game may pass instead of its own: returns [-1,1) and advances *seed */
float Wpn_RandSigned(unsigned int *seed);

void  Wpn_Reset(wpn_player_t *p);
/* gives the weapon with a full magazine and the default reserve; returns 0 if id is unknown */
int   Wpn_Give(wpn_player_t *p, int id);
/* switches to a carried weapon: starts the draw delay, cancels reloads and zoom. Returns 0 if refused. */
int   Wpn_Select(wpn_player_t *p, int id, float now);

/* returns 1 if a shot was fired (shot filled), 0 otherwise. rand returns [-1,1). */
int   Wpn_PrimaryAttack(wpn_player_t *p, const wpn_input_t *in, float now, unsigned int *seed, wpn_shot_t *shot);
/* starts a reload if the magazine is not full and reserve ammo exists. Returns 1 if started. */
int   Wpn_Reload(wpn_player_t *p, float now);
/* call every frame: finishes reloads, lets accuracy recover while not firing */
void  Wpn_Think(wpn_player_t *p, float now);
/* secondary: toggles scope on scoped weapons. Returns the new zoom level, -1 if the weapon has no scope. */
int   Wpn_Scope(wpn_player_t *p, float now);
/* what the secondary attack button does for the current weapon */
#define WPN_SEC_NONE      0            /* nothing */
#define WPN_SEC_SCOPE     1            /* zoom level changed (p->scoped) */
#define WPN_SEC_SILENCER  2            /* USP / M4A1: silencer toggled, p->mode, WPN_EV_ATTACH or WPN_EV_DETACH set */
#define WPN_SEC_BURST     3            /* Glock 18 / FAMAS: burst mode toggled, p->mode */
#define WPN_SEC_BUSY      4            /* the weapon has one, but not right now (reloading, firing, drawing) */
int   Wpn_Secondary(wpn_player_t *p, float now);
/* call every frame before Wpn_PrimaryAttack: fires the rest of a burst (1 = shot filled). */
int   Wpn_BurstShot(wpn_player_t *p, const wpn_input_t *in, float now, unsigned int *seed, wpn_shot_t *shot);
/* shotguns (pellets > 1) reload one shell at a time; firing between shells interrupts the reload. */
int   Wpn_IsShotgun(const wpn_def_t *w);
/* shell reload times in seconds: start, per shell, finish. 0 for weapons that do not reload that way. */
void  Wpn_ShellTimes(int id, float *start, float *insert, float *end);
/* slots: 1 primary, 2 pistol, 3 knife, 0 unknown. Only one weapon per slot can be carried by pickup. */
int   Wpn_Slot(int id);
/* removes a carried weapon (not the knife). Returns 1 and fills *clip, *ammo (the reserve that goes with it:
 * the whole reserve of its ammo type unless another carried weapon uses that type) on success. If it was the
 * current weapon, the best remaining one (primary, pistol, knife) is selected with a draw delay. */
int   Wpn_Drop(wpn_player_t *p, int id, float now, int *clip, int *ammo);
/* adds a dropped weapon with the clip and reserve it carried. Refused (0) if the slot is taken or id is unknown.
 * Reserve is added up to the weapon's maxammo. Does not switch to it unless nothing is held. */
int   Wpn_Pickup(wpn_player_t *p, int id, int clip, int ammo);
/* the id of the weapon the player carries in `slot`, 0 if none */
int   Wpn_InSlot(const wpn_player_t *p, int slot);

/* movement speed limit for the current weapon, for pm.clientmaxspeed (0 = none) */
float Wpn_MaxSpeed(const wpn_player_t *p);

/* current spread for the state in `in` */
float Wpn_Spread(const wpn_player_t *p, const wpn_input_t *in);

/* damage of one bullet hitting `hitgroup` at `dist` units, before armor. `power` is the remaining damage factor after penetration (1.0 for a clean hit). */
float Wpn_RawDamage(const wpn_def_t *w, int hitgroup, float dist, float power);

/* armor: applies CS 1.6 armor absorption. `health_damage` is the health lost, `armor_loss` the armor lost;
 * armor is the current armor value, hasarmor_for_hit is 1 if armor protects this hitgroup (not legs, and helmet needed for head). */
void  Wpn_ArmorDamage(float damage, float armorratio, float armor, int protects, float *health_damage, float *armor_loss);

/* wall penetration: given a bullet that hit a wall of `thickness` units, returns the remaining power factor (0 = stopped). */
float Wpn_Penetrate(const wpn_def_t *w, float power, float thickness, int material_is_thin);

/* material-aware penetration: `powscale` and `dmgmod` come from Mat_Params(). The wall can be crossed if it is not thicker than
 * the ammo's penetration power times powscale. Returns the new power factor (power * dmgmod), 0 if stopped. */
float Wpn_PenetrateMat(const wpn_def_t *w, float power, float thickness, float powscale, float dmgmod);

#endif
