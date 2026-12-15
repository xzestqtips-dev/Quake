/*
 * sv_wpn.c - glue between Quake's server and the CS 1.6 weapon logic in wpn_cs.c.
 *
 * SV_CSWeaponInit()        registers cvar + commands (called from SV_CSInit)
 * SV_CSPrecache()          precaches models/v_<weapon>.mdl and the weapon sounds for every file that exists (before the server goes active)
 * SV_CSAttackInput()       the client's attack bit, kept here so QuakeC never sees button0 (it would fire its own weapons)
 * SV_CSWeaponFrame()       per player, per server frame: think, fire, trace, damage
 * SV_CSWeaponMaxSpeed()    speed limit of the weapon in hand, -1 if CS weapons are not driving this player
 * SV_CSClientData()        called just before the clientdata message is built: view model, weaponframe, ammo
 *
 * View model animation: .weaponframe carries (counter << 2) | trigger, trigger 0 draw, 1 fire, 2 reload.  The counter
 * changes on every event, so repeating a trigger still changes the byte.  The client (gl_studio.c) feeds it to the
 * animation state machine; see studio_wpnproto.
 *
 * Sounds: sound/weapons/<file>.wav (or sounds/weapons/<file>.wav, see SV_CSFindSound).  Fire sounds are played here on every shot.
 * Reload (clip out / clip in) and draw sounds are played here only when the view model has no 5004 sound event in its
 * reload / draw sequences, because gl_studio.c already plays those; otherwise they would sound twice.  Cvar cs_wpnsound 0 = silent.
 *
 * Damage goes through the progs' T_Damage so kills, scores and pain sounds still work; CS armor is applied here
 * and Quake's own armor is switched off around the call.
 *
 * Cvar cs_wpn 0 returns the player to the progs' weapons.
 * Commands: cs_give <weapon>, cs_use <weapon>, cs_reload, cs_scope, cs_weapons
 */
#include "quakedef.h"
#include "pm_cs.h"
#include "wpn_cs.h"
#include "studio.h"

cvar_t	cs_wpn = {"cs_wpn", "1"};
cvar_t	cs_wpnsound = {"cs_wpnsound", "1"};

dfunction_t *ED_FindFunction (char *name);

typedef struct
{
	int				init;
	int				dead;
	float			lasttime;
	int				attack;			// client's attack bit
	int				wantreload;
	int				lastweapon;
	int				reloading;		// a reload was running at the end of the last frame
	int				animctr;		// view model trigger counter (6 bits)
	int				animframe;		// what goes out as .weaponframe: counter << 2 | trigger
	int				sndalt;			// alternates between the fire sounds of a weapon
	int				npend;			// timed sounds not yet played (clip out / clip in)
	float			pendtime[2];
	char			*pendname[2];
	unsigned int	seed;
	wpn_player_t	p;
} wslot_t;

static wslot_t	slots[MAX_SCOREBOARD];
static char		*viewmodel[WPN_MAXID];	// precached names, NULL = none

// precached sound names per weapon, NULL = no such file.  Names are as the client sees them ("weapons/ak47-1.wav").
static char		*snd_fire[WPN_MAXID][2];
static char		*snd_clipout[WPN_MAXID];
static char		*snd_clipin[WPN_MAXID];
static char		*snd_draw[WPN_MAXID];

// fire sound files (without "weapons/" and ".wav") of the stock CS 1.6 weapons, written from memory; a missing file is skipped
typedef struct
{
	int			id;
	const char	*fire[2];
} wsnd_t;

static const wsnd_t	firesounds[] =
{
	{WPN_P228,		{"p228-1",			NULL}},
	{WPN_SCOUT,		{"scout_fire-1",	NULL}},
	{WPN_XM1014,	{"xm1014-1",		NULL}},
	{WPN_MAC10,		{"mac10-1",			NULL}},
	{WPN_AUG,		{"aug-1",			NULL}},
	{WPN_ELITE,		{"elite_fire",		NULL}},
	{WPN_FIVESEVEN,	{"fiveseven-1",		NULL}},
	{WPN_UMP45,		{"ump45-1",			NULL}},
	{WPN_SG550,		{"sg550-1",			NULL}},
	{WPN_GALIL,		{"galil-1",			NULL}},
	{WPN_FAMAS,		{"famas-1",			NULL}},
	{WPN_USP,		{"usp_unsil-1",		NULL}},
	{WPN_GLOCK18,	{"glock18-2",		NULL}},
	{WPN_AWP,		{"awp1",				NULL}},
	{WPN_MP5N,		{"mp5-1",			"mp5-2"}},
	{WPN_M249,		{"m249-1",			"m249-2"}},
	{WPN_M3,		{"m3-1",				NULL}},
	{WPN_M4A1,		{"m4a1_unsil-1",	"m4a1_unsil-2"}},
	{WPN_TMP,		{"tmp-1",			NULL}},
	{WPN_G3SG1,		{"g3sg1-1",			NULL}},
	{WPN_DEAGLE,	{"deagle-1",		"deagle-2"}},
	{WPN_SG552,		{"sg552-1",		"sg552-2"}},
	{WPN_AK47,		{"ak47-1",			"ak47-2"}},
	{WPN_KNIFE,		{"knife_slash1",	"knife_slash2"}},
	{WPN_P90,		{"p90-1",			NULL}}
};

static const char *SV_CSViewModelFile (const wpn_def_t *w)
{
	// the model files drop the "navy" of the MP5 and are otherwise the class name without "weapon_"
	if (w->id == WPN_MP5N)
		return "mp5";
	return w->name + 7;
}

/*
==================
SV_CSFindSound: "weapons/ak47-1.wav" -> the name to precache, or NULL if the file does not exist.
Quake's own folder is sound/ (the client loads "sound/<name>").  A sounds/ folder is accepted too, loose files only,
by naming the sound "../sounds/<name>", which the client turns into sound/../sounds/<name>.
==================
*/
static char *SV_CSFindSound (const char *file, char *out, int outsize)
{
	char	path[MAX_QPATH + 16];
	FILE	*f;

	if (strlen (file) + 8 >= (size_t)outsize || strlen (file) + 16 >= sizeof(path))
		return NULL;
	sprintf (path, "sound/%s", file);
	COM_FOpenFile (path, &f);
	if (f)
	{
		fclose (f);
		strcpy (out, file);
		return out;
	}
	sprintf (path, "sound/../sounds/%s", file);
	COM_FOpenFile (path, &f);
	if (f)
	{
		fclose (f);
		sprintf (out, "../sounds/%s", file);
		return out;
	}
	return NULL;
}

// adds an existing sound file to the precache table; returns the stored name, NULL if missing or the table is full
static char *SV_CSPrecacheSound (const char *file)
{
	char	name[MAX_QPATH];
	char	*copy;
	int		n;

	if (!SV_CSFindSound (file, name, sizeof(name)))
		return NULL;
	for (n = 1; n < MAX_SOUNDS && sv.sound_precache[n]; n++)
		if (!strcmp (sv.sound_precache[n], name))
			return sv.sound_precache[n];
	if (n >= MAX_SOUNDS)
		return NULL;
	copy = Hunk_AllocName (strlen (name) + 1, "wpnsnd");
	strcpy (copy, name);
	sv.sound_precache[n] = copy;
	return copy;
}

// 1 if the view model has a 5004 sound event in a sequence whose label contains `what` ("reload", "draw")
static int SV_CSModelHasSound (model_t *m, const char *what)
{
	const studio_t			*s;
	const mstudioseqdesc_t	*q;
	const mstudioevent_t	*ev;
	char						label[33];
	int							i, k, c;

	if (!m || m->type != mod_studio || !m->studio)
		return 0;
	s = m->studio;
	for (i = 0; i < STUDIO_HDR(s)->numseq; i++)
	{
		q = Studio_Seq (s, i);
		memcpy (label, q->label, 32);
		label[32] = 0;
		for (k = 0; label[k]; k++)
		{
			c = (unsigned char)label[k];
			if (c >= 'A' && c <= 'Z')
				label[k] = (char)(c + 32);
		}
		if (!strstr (label, what) || q->numevents <= 0)
			continue;
		ev = (const mstudioevent_t *)(s->data + q->eventindex);
		for (k = 0; k < q->numevents; k++)
			if (ev[k].event == 5004)
				return 1;
	}
	return 0;
}

static void SV_CSPrecacheSounds (int id, const wpn_def_t *w, int slot)
{
	char		file[MAX_QPATH];
	const char	*base = SV_CSViewModelFile (w);
	model_t		*m = slot >= 0 ? sv.models[slot] : NULL;
	int			i, k, n = 0;

	if (!cs_wpnsound.value)
		return;
	for (i = 0; i < (int)(sizeof(firesounds) / sizeof(firesounds[0])); i++)
		if (firesounds[i].id == id)
		{
			for (k = 0; k < 2; k++)
			{
				if (!firesounds[i].fire[k])
					continue;
				sprintf (file, "weapons/%s.wav", firesounds[i].fire[k]);
				snd_fire[id][n] = SV_CSPrecacheSound (file);
				if (snd_fire[id][n])
					n++;		// only files that exist are kept, packed to the front
			}
			break;
		}
	// the model's own events win: fall back to server side sounds only where the model has none
	if (!SV_CSModelHasSound (m, "reload"))
	{
		sprintf (file, "weapons/%s_clipout.wav", base);
		snd_clipout[id] = SV_CSPrecacheSound (file);
		sprintf (file, "weapons/%s_clipin.wav", base);
		snd_clipin[id] = SV_CSPrecacheSound (file);
	}
	if (!SV_CSModelHasSound (m, "draw"))
	{
		if (id == WPN_KNIFE)
			strcpy (file, "weapons/knife_deploy1.wav");
		else
			sprintf (file, "weapons/%s_deploy.wav", base);
		snd_draw[id] = SV_CSPrecacheSound (file);
	}
}

/*
==================
SV_CSPrecache: called right before sv.state = ss_active.
Only models that exist on the search path are precached, so a missing file costs nothing.
==================
*/
void SV_CSPrecache (void)
{
	int			id, slot;
	char		name[64];
	FILE		*f;
	char		*copy;
	const wpn_def_t	*w;

	memset (viewmodel, 0, sizeof(viewmodel));
	memset (snd_fire, 0, sizeof(snd_fire));
	memset (snd_clipout, 0, sizeof(snd_clipout));
	memset (snd_clipin, 0, sizeof(snd_clipin));
	memset (snd_draw, 0, sizeof(snd_draw));
	if (!cs_wpn.value)
		return;
	for (id = 1; id < WPN_MAXID; id++)
	{
		w = Wpn_Def (id);
		if (!w)
			continue;
		slot = -1;
		// cstrike/models/v_<weapon>.mdl, or cstrike/models/mdl/v_<weapon>.mdl
		sprintf (name, "models/v_%s.mdl", SV_CSViewModelFile (w));
		COM_FOpenFile (name, &f);
		if (!f)
		{
			sprintf (name, "models/mdl/v_%s.mdl", SV_CSViewModelFile (w));
			COM_FOpenFile (name, &f);
		}
		if (!f)
		{
			SV_CSPrecacheSounds (id, w, -1);
			continue;
		}
		fclose (f);
		for (slot = 0; slot < MAX_MODELS && sv.model_precache[slot]; slot++)
			if (!strcmp (sv.model_precache[slot], name))
				break;
		if (slot >= MAX_MODELS)
		{
			SV_CSPrecacheSounds (id, w, -1);
			continue;		// table full
		}
		if (!sv.model_precache[slot])
		{
			copy = Hunk_AllocName (strlen (name) + 1, "wpnmdl");
			strcpy (copy, name);
			sv.model_precache[slot] = copy;
			sv.models[slot] = Mod_ForName (copy, true);
		}
		viewmodel[id] = sv.model_precache[slot];
		SV_CSPrecacheSounds (id, w, slot);
	}
}

static void SV_CSSetViewModel (edict_t *ent, wslot_t *s)
{
	char	*m = (s->p.weapon > 0 && s->p.weapon < WPN_MAXID) ? viewmodel[s->p.weapon] : NULL;
	long	d;

	if (!m)
	{
		ent->v.weaponmodel = 0;		// the empty string (pr_strings[0])
		return;
	}
	d = (long)(m - pr_strings);
	if (d <= 0 || d > 0x7fffffff)
	{
		Con_DPrintf ("SV_CSSetViewModel: string offset out of range\n");
		return;
	}
	ent->v.weaponmodel = (int)d;
}

void SV_CSAttackInput (int clientnum, int attack)
{
	if (clientnum < 0 || clientnum >= MAX_SCOREBOARD)
		return;
	slots[clientnum].attack = attack;
}

#define CSANIM_DRAW		0
#define CSANIM_FIRE		1
#define CSANIM_RELOAD	2

static void SV_CSAnim (wslot_t *s, int trig)
{
	s->animctr = (s->animctr + 1) & 63;
	s->animframe = (s->animctr << 2) | (trig & 3);
}

/*
==================
Sounds.  Fire plays on CHAN_WEAPON (1); reload and draw use CHAN_ITEM (3) so a shot does not cut them off.
==================
*/
static void SV_CSPlay (edict_t *ent, int channel, char *name)
{
	if (name && cs_wpnsound.value)
		SV_StartSound (ent, channel, name, 255, 1.0f);	// attenuation 1 = ATTN_NORM
}

static void SV_CSSoundFire (edict_t *ent, wslot_t *s)
{
	int		id = s->p.weapon;
	int		n;

	if (id <= 0 || id >= WPN_MAXID || !snd_fire[id][0])
		return;
	n = snd_fire[id][1] ? 2 : 1;
	s->sndalt = (s->sndalt + 1) % n;
	SV_CSPlay (ent, 1, snd_fire[id][s->sndalt]);
}

// a weapon was taken out: drop any timed sounds of the one before and play the draw sound
static void SV_CSSoundDraw (edict_t *ent, wslot_t *s)
{
	int		id = s->p.weapon;

	s->npend = 0;
	if (id > 0 && id < WPN_MAXID)
		SV_CSPlay (ent, 3, snd_draw[id]);
}

// a reload started: clip out a third of the way in, clip in at two thirds (the model events of real CS times differ per weapon)
static void SV_CSSoundReload (wslot_t *s, float now)
{
	int		id = s->p.weapon;
	float	dur = s->p.reloaddone - now;

	s->npend = 0;
	if (id <= 0 || id >= WPN_MAXID || dur <= 0)
		return;
	if (snd_clipout[id])
	{
		s->pendtime[s->npend] = now + dur * 0.33f;
		s->pendname[s->npend++] = snd_clipout[id];
	}
	if (snd_clipin[id])
	{
		s->pendtime[s->npend] = now + dur * 0.66f;
		s->pendname[s->npend++] = snd_clipin[id];
	}
}

static void SV_CSSoundPending (edict_t *ent, wslot_t *s, float now)
{
	int		i, k = 0;

	if (!s->npend)
		return;
	if (s->p.reloaddone <= 0)		// the reload ended or was cancelled
	{
		s->npend = 0;
		return;
	}
	for (i = 0; i < s->npend; i++)
	{
		if (now >= s->pendtime[i])
			SV_CSPlay (ent, 3, s->pendname[i]);
		else
		{
			s->pendtime[k] = s->pendtime[i];
			s->pendname[k++] = s->pendname[i];
		}
	}
	s->npend = k;
}

float SV_CSWeaponMaxSpeed (int clientnum)
{
	wslot_t	*s;

	if (!cs_wpn.value || clientnum < 0 || clientnum >= MAX_SCOREBOARD)
		return -1;
	s = &slots[clientnum];
	if (!s->init || !s->p.weapon)
		return -1;
	return Wpn_MaxSpeed (&s->p);
}

/*
==================
Damage: through the progs' T_Damage(targ, inflictor, attacker, damage); without it the health is reduced directly.
==================
*/
static void SV_CSTakeDamage (edict_t *targ, edict_t *attacker, float dmg)
{
	dfunction_t	*f;
	int			oself, oother;

	if (dmg <= 0)
		return;
	f = ED_FindFunction ("T_Damage");
	if (!f)
	{
		targ->v.health -= dmg;
		return;
	}
	oself = pr_global_struct->self;
	oother = pr_global_struct->other;
	pr_global_struct->self = EDICT_TO_PROG (attacker);
	pr_global_struct->other = EDICT_TO_PROG (targ);
	G_INT(OFS_PARM0) = EDICT_TO_PROG (targ);
	G_INT(OFS_PARM1) = EDICT_TO_PROG (attacker);
	G_INT(OFS_PARM2) = EDICT_TO_PROG (attacker);
	G_FLOAT(OFS_PARM3) = dmg;
	PR_ExecuteProgram (f - pr_functions);
	pr_global_struct->self = oself;
	pr_global_struct->other = oother;
}

static int SV_CSHitGroup (edict_t *targ, vec3_t hitpos)
{
	float	h, frac;

	h = targ->v.maxs[2] - targ->v.mins[2];
	if (h <= 0)
		return HITGROUP_CHEST;
	frac = (hitpos[2] - (targ->v.origin[2] + targ->v.mins[2])) / h;
	if (frac >= 0.85f)	return HITGROUP_HEAD;
	if (frac >= 0.62f)	return HITGROUP_CHEST;
	if (frac >= 0.45f)	return HITGROUP_STOMACH;
	return HITGROUP_LEFTLEG;
}

static void SV_CSDamageEntity (edict_t *attacker, edict_t *targ, const wpn_def_t *w, float dist, float power, vec3_t hitpos)
{
	int		hg, protects, savedtype;
	float	dmg, hp, al, armor;

	hg = SV_CSHitGroup (targ, hitpos);
	dmg = Wpn_RawDamage (w, hg, dist, power);
	armor = targ->v.armorvalue;
	protects = (((int)targ->v.flags & FL_CLIENT) && hg != HITGROUP_LEFTLEG && hg != HITGROUP_RIGHTLEG) ? 1 : 0;
	Wpn_ArmorDamage (dmg, w->armorratio, armor, protects, &hp, &al);

	targ->v.armorvalue = armor - al > 0 ? armor - al : 0;
	savedtype = (int)targ->v.armortype;
	targ->v.armortype = 0;			// the progs must not absorb a second time
	SV_CSTakeDamage (targ, attacker, hp);
	targ->v.armortype = targ->v.armorvalue > 0 ? savedtype : 0;

	SV_StartParticle (hitpos, vec3_origin, 73, 20);
}

static void SV_CSGunshotEffect (vec3_t pos)
{
	if (sv.datagram.cursize > sv.datagram.maxsize - 16)
		return;
	MSG_WriteByte (&sv.datagram, svc_temp_entity);
	MSG_WriteByte (&sv.datagram, TE_GUNSHOT);
	MSG_WriteCoord (&sv.datagram, pos[0]);
	MSG_WriteCoord (&sv.datagram, pos[1]);
	MSG_WriteCoord (&sv.datagram, pos[2]);
}

/*
==================
One bullet: trace, damage what it hits, and for walls try to pass through (up to 4 walls).
==================
*/
static void SV_CSBullet (edict_t *attacker, const wpn_def_t *w, vec3_t start, vec3_t dir)
{
	float	power = 1.0f, travelled = 0, left;
	int		walls, step;
	vec3_t	org, end, p;
	trace_t	tr;

	VectorCopy (start, org);
	for (walls = 0; walls < 5; walls++)
	{
		left = w->range - travelled;
		if (left <= 1.0f)
			break;
		VectorMA (org, left, dir, end);
		tr = SV_Move (org, vec3_origin, vec3_origin, end, MOVE_NORMAL, attacker);
		travelled += tr.fraction * left;
		if (tr.fraction >= 1.0f)
			break;

		if (tr.ent && tr.ent != sv.edicts && tr.ent->v.takedamage)
		{
			SV_CSDamageEntity (attacker, tr.ent, w, travelled, power, tr.endpos);
			break;			// bullets stop in bodies
		}

		SV_CSGunshotEffect (tr.endpos);
		if (w->penetration <= 0)
			break;
		// find where the wall ends along the line
		for (step = 1; step <= 64; step++)
		{
			VectorMA (tr.endpos, (float)step, dir, p);
			if (SV_PointContents (p) != CONTENTS_SOLID)
				break;
		}
		if (step > 64)
			break;
		power = Wpn_Penetrate (w, power, (float)step, 0);
		if (power <= 0.05f)
			break;
		travelled += (float)step;
		VectorMA (tr.endpos, (float)step + 0.5f, dir, org);
	}
}

static void SV_CSInitLoadout (edict_t *ent, wslot_t *s)
{
	unsigned int seed = s->seed;

	memset (s, 0, sizeof(*s));
	s->seed = seed ? seed : (unsigned int)(NUM_FOR_EDICT (ent) * 2654435761u + 1);
	Wpn_Reset (&s->p);
	Wpn_Give (&s->p, WPN_KNIFE);
	Wpn_Give (&s->p, WPN_USP);
	Wpn_Select (&s->p, WPN_USP, (float)sv.time);
	s->p.nextattack = (float)sv.time;
	s->lastweapon = s->p.weapon;
	s->init = 1;
	SV_CSAnim (s, CSANIM_DRAW);
	SV_CSSoundDraw (ent, s);
}

void SV_CSWeaponFrame (edict_t *ent, int clientnum)
{
	wslot_t			*s;
	const wpn_def_t	*w;
	wpn_input_t		in;
	wpn_shot_t		shot;
	vec3_t			start;
	float			now;
	int				i;

	if (!cs_wpn.value || clientnum < 0 || clientnum >= MAX_SCOREBOARD)
		return;
	s = &slots[clientnum];
	now = (float)sv.time;

	if (ent->v.health <= 0)
	{
		s->dead = 1;
		return;			// dead players: the progs handle respawn
	}
	if (!s->init || s->dead || now < s->lasttime)
		SV_CSInitLoadout (ent, s);
	s->lasttime = now;

	ent->v.button0 = 0;	// the progs never see the attack bit
	w = Wpn_Def (s->p.weapon);
	if (!w)
		return;

	memset (&in, 0, sizeof(in));
	AngleVectors (ent->v.v_angle, in.forward, in.right, in.up);
	in.speed2d = (float)sqrt (ent->v.velocity[0] * ent->v.velocity[0] + ent->v.velocity[1] * ent->v.velocity[1]);
	in.onground = ((int)ent->v.flags & FL_ONGROUND) != 0;
	in.ducking = ((int)ent->v.flags & PM_FL_DUCKING) != 0;
	in.attack = s->attack;

	Wpn_Think (&s->p, now);
	if (s->wantreload)
	{
		Wpn_Reload (&s->p, now);
		s->wantreload = 0;
	}
	if (in.attack && w->clipsize > 0 && s->p.clip[w->id] <= 0 && s->p.reloaddone <= 0)
		Wpn_Reload (&s->p, now);		// auto reload on an empty magazine
	if (s->p.reloaddone > 0 && !s->reloading)
	{
		SV_CSAnim (s, CSANIM_RELOAD);
		SV_CSSoundReload (s, now);
	}
	s->reloading = s->p.reloaddone > 0;
	SV_CSSoundPending (ent, s, now);

	if (Wpn_PrimaryAttack (&s->p, &in, now, &s->seed, &shot))
	{
		VectorAdd (ent->v.origin, ent->v.view_ofs, start);
		for (i = 0; i < shot.count; i++)
			SV_CSBullet (ent, w, start, shot.dir[i]);
		ent->v.punchangle[0] = s->p.punch[0];
		ent->v.punchangle[1] = s->p.punch[1];
		SV_CSAnim (s, CSANIM_FIRE);
		SV_CSSoundFire (ent, s);
	}

	if (s->lastweapon != s->p.weapon)
	{
		s->lastweapon = s->p.weapon;
		s->reloading = 0;
		SV_CSAnim (s, CSANIM_DRAW);
		SV_CSSoundDraw (ent, s);
	}
}

/*
==================
Runs right before SV_WriteClientdataToMessage builds its message, after the progs have run for the frame, so what the
progs wrote into .weaponmodel / .weaponframe / .currentammo does not reach the client.
==================
*/
void SV_CSClientData (edict_t *ent)
{
	int				n = NUM_FOR_EDICT (ent) - 1;
	wslot_t			*s;
	const wpn_def_t	*w;

	if (!cs_wpn.value || n < 0 || n >= MAX_SCOREBOARD)
		return;
	s = &slots[n];
	if (!s->init || ent->v.health <= 0)
		return;
	w = Wpn_Def (s->p.weapon);
	if (!w)
		return;

	SV_CSSetViewModel (ent, s);
	// with a view model the frame byte is the animation trigger; without one nothing is drawn anyway
	ent->v.weaponframe = viewmodel[s->p.weapon] ? s->animframe : 0;
	if (w->clipsize <= 0)
	{
		ent->v.currentammo = 0;
		ent->v.ammo_shells = 0;
	}
	else
	{
		ent->v.currentammo = s->p.clip[w->id];
		ent->v.ammo_shells = s->p.ammo[w->ammotype];
	}
}

/*
==================
Commands (run on the server for the issuing client; from the local console they are forwarded)
==================
*/
static int SV_CSWeaponFromArg (char *arg)
{
	const wpn_def_t	*w;
	char			name[40];
	int				n;

	if (!arg[0])
		return 0;
	if (arg[0] >= '0' && arg[0] <= '9')
	{
		n = atoi (arg);
		return Wpn_Def (n) ? n : 0;
	}
	w = Wpn_DefByName (arg);
	if (!w)
	{
		sprintf (name, "weapon_%.30s", arg);
		w = Wpn_DefByName (name);
	}
	return w ? w->id : 0;
}

static wslot_t *SV_CSCmdSlot (void)
{
	int		n;

	if (cmd_source == src_command)
	{
		Cmd_ForwardToServer ();
		return NULL;
	}
	if (!cs_wpn.value)
		return NULL;
	n = host_client - svs.clients;
	if (n < 0 || n >= MAX_SCOREBOARD || !slots[n].init)
		return NULL;
	return &slots[n];
}

static void CS_Give_f (void)
{
	wslot_t	*s = SV_CSCmdSlot ();
	int		id;

	if (!s)
		return;
	if (pr_global_struct->deathmatch && !host_client->privileged)
		return;
	id = SV_CSWeaponFromArg (Cmd_Argv (1));
	if (!id)
	{
		SV_ClientPrintf ("cs_give: unknown weapon (see cs_weapons)\n");
		return;
	}
	Wpn_Give (&s->p, id);
	Wpn_Select (&s->p, id, (float)sv.time);
}

static void CS_Use_f (void)
{
	wslot_t	*s = SV_CSCmdSlot ();
	int		id;

	if (!s)
		return;
	id = SV_CSWeaponFromArg (Cmd_Argv (1));
	if (!id || !Wpn_Select (&s->p, id, (float)sv.time))
		SV_ClientPrintf ("cs_use: you do not have that weapon\n");
}

static void CS_Reload_f (void)
{
	wslot_t	*s = SV_CSCmdSlot ();

	if (s)
		s->wantreload = 1;
}

static void CS_Scope_f (void)
{
	wslot_t	*s = SV_CSCmdSlot ();

	if (s)
		Wpn_Scope (&s->p, (float)sv.time);
}

static void CS_Weapons_f (void)
{
	int				id;
	const wpn_def_t	*w;

	for (id = 1; id < WPN_MAXID; id++)
	{
		w = Wpn_Def (id);
		if (w)
			Con_Printf ("%2d  %s\n", id, w->name + 7);
	}
}

void SV_CSWeaponInit (void)
{
	Cvar_RegisterVariable (&cs_wpn);
	Cvar_RegisterVariable (&cs_wpnsound);
	Cmd_AddCommand ("cs_give", CS_Give_f);
	Cmd_AddCommand ("cs_use", CS_Use_f);
	Cmd_AddCommand ("cs_reload", CS_Reload_f);
	Cmd_AddCommand ("cs_scope", CS_Scope_f);
	Cmd_AddCommand ("cs_weapons", CS_Weapons_f);
}
