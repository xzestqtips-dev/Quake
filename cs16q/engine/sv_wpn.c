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
 * Dry fire (empty magazine, nothing to reload with) and footsteps (player/pl_step1-4.wav, or pl_dirt1-4.wav) are played here too.
 * Scope: when the zoom of the weapon in hand changes, "cs_zoomfov <deg>;cs_zoomscope <0|1>" is stuffed to the client (gl_csfx.c).
 * Bullets that hit the world also send TE_CSDECAL (position + normal) for bullet holes.
 *
 * Weapon modes: cs_scope (the secondary attack) also toggles the USP / M4A1 silencer and the Glock 18 / FAMAS burst; shotguns reload shell by shell
 * (Wpn_Think events); .weaponframe carries the animation event for all of it, see SV_CSAnim.
 *
 * Damage goes through the progs' T_Damage so kills, scores and pain sounds still work; CS armor is applied here
 * and Quake's own armor is switched off around the call.
 *
 * Cvar cs_wpn 0 returns the player to the progs' weapons.
 * Penetration: the surface a bullet hits is found by walking the world's BSP nodes along the ray (the same walk as the
 * light point lookup), its texture name goes through material_cs.c (sound/materials.txt), and the material sets how thick
 * a wall the bullet can cross and how much damage it keeps. Brush entities (doors) have no lookup yet and count as concrete.
 *
 * Dropped weapons: plain MOVETYPE_TOSS edicts with models/w_<weapon>.mdl (if the file exists), kept in a small table
 * here. The progs never see them (no touch function); pickup is a distance check per player per frame, so it works
 * with any progs. One weapon per slot (primary / pistol): walk over a weapon to take it when the slot is free,
 * cs_pickup to swap with the nearest one. A dead player drops primary and pistol.
 *
 * Commands: cs_give <weapon>, cs_use <weapon>, cs_reload, cs_scope (secondary attack: zoom / silencer / burst), cs_weapons,
 * cs_drop [weapon], cs_pickup
 */
#include "quakedef.h"
#include "pm_cs.h"
#include "wpn_cs.h"
#include "studio.h"
#include "material_cs.h"

cvar_t	cs_wpn = {"cs_wpn", "1"};
cvar_t	cs_wpnsound = {"cs_wpnsound", "1"};
cvar_t	cs_footsteps = {"cs_footsteps", "1"};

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
	int				animframe;		// counter << 3 | event; the silencer bit is added when it goes out as .weaponframe
	int				zoomkey;		// weapon * 4 + zoom level last sent to the client, 0 = none
	int				stepidx;
	float			nextstep;
	float			drynext;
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
static char		*snd_firesil[WPN_MAXID][2];	// the same with the silencer on (USP, M4A1)
static char		*snd_insert[WPN_MAXID];			// shotgun: a shell goes in
static char		*snd_pump[WPN_MAXID];			// shotgun: the pump after the last shell
static char		*snd_dry[2];			// dry fire: pistol, rifle
static char		*snd_step[4];
static int		nsteps;

// fire sound files (without "weapons/" and ".wav") of the stock CS 1.6 weapons, written from memory; a missing file is skipped
typedef struct
{
	int			id;
	const char	*fire[2];
} wsnd_t;

// fire sounds with the silencer on, also from memory
static const wsnd_t	silsounds[] =
{
	{WPN_USP,		{"usp1",				"usp2"}},
	{WPN_M4A1,		{"m4a1-1",			NULL}}
};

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
#define CSCHAN_ITEM		3
#define CSATTN_NORM		1

#define MAX_CSDROPS		32
#define CSDROP_OWNERLOCK 1.0f		// seconds before the thrower can take it back
#define CSDROP_RADIUS		36.0f		// walk-over pickup distance (horizontal)
#define CSDROP_SWAPRADIUS	72.0f		// cs_pickup reach

typedef struct
{
	edict_t	*ent;				// NULL = unused entry
	int		weapon, clip, ammo;
	int		owner;				// client number of the thrower, -1 none
	float	locktime;			// server time until which the owner may not pick it up
	float	born;
} csdrop_t;

static csdrop_t	drops[MAX_CSDROPS];
static char		*wmodel[WPN_MAXID];		// precached world model names, NULL = none
static char		*pickupsound;			// precached sound name, NULL = none

static const char *SV_CSViewModelFile (const wpn_def_t *w)
{
	// the model files drop the "navy" of the MP5 and are otherwise the class name without "weapon_"
	if (w->id == WPN_MP5N)
		return "mp5";
	return w->name + 7;
}

static char *SV_CSPrecacheFile (const char *name, int sound)
{
	FILE	*f;
	char	**table = sound ? sv.sound_precache : sv.model_precache;
	int		max = sound ? MAX_SOUNDS : MAX_MODELS;
	int		slot;
	char	*copy;
	char	path[96];

	sprintf (path, sound ? "sound/%s" : "%s", name);
	COM_FOpenFile (path, &f);
	if (!f)
		return NULL;
	fclose (f);
	for (slot = 0; slot < max && table[slot]; slot++)
		if (!strcmp (table[slot], name))
			return table[slot];
	if (slot >= max)
		return NULL;
	copy = Hunk_AllocName (strlen (name) + 1, "wpnfile");
	strcpy (copy, name);
	table[slot] = copy;
	if (!sound)
		sv.models[slot] = Mod_ForName (copy, true);
	return copy;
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
	for (i = 0; i < (int)(sizeof(silsounds) / sizeof(silsounds[0])); i++)
		if (silsounds[i].id == id)
		{
			n = 0;
			for (k = 0; k < 2; k++)
			{
				if (!silsounds[i].fire[k])
					continue;
				sprintf (file, "weapons/%s.wav", silsounds[i].fire[k]);
				snd_firesil[id][n] = SV_CSPrecacheSound (file);
				if (snd_firesil[id][n])
					n++;
			}
			break;
		}
	if (Wpn_IsShotgun (w))
	{
		if (!SV_CSModelHasSound (m, "insert"))
		{
			sprintf (file, "weapons/%s_insertshell.wav", base);
			snd_insert[id] = SV_CSPrecacheSound (file);
		}
		if (!SV_CSModelHasSound (m, "after"))
		{
			sprintf (file, "weapons/%s_pump.wav", base);
			snd_pump[id] = SV_CSPrecacheSound (file);
		}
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

// dry fire and footstep sounds, which belong to no weapon
static void SV_CSPrecacheCommon (void)
{
	static const char *const stepsets[2] = {"player/pl_step%d.wav", "player/pl_dirt%d.wav"};
	char	file[MAX_QPATH];
	int		set, i;

	if (cs_wpnsound.value)
	{
		snd_dry[0] = SV_CSPrecacheSound ("weapons/dryfire_pistol.wav");
		snd_dry[1] = SV_CSPrecacheSound ("weapons/dryfire_rifle.wav");
	}
	if (!cs_footsteps.value)
		return;
	for (set = 0; set < 2 && !nsteps; set++)
		for (i = 1; i <= 4; i++)
		{
			sprintf (file, stepsets[set], i);
			snd_step[nsteps] = SV_CSPrecacheSound (file);
			if (snd_step[nsteps])
				nsteps++;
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
	memset (snd_dry, 0, sizeof(snd_dry));
	memset (snd_firesil, 0, sizeof(snd_firesil));
	memset (snd_insert, 0, sizeof(snd_insert));
	memset (snd_pump, 0, sizeof(snd_pump));
	memset (snd_step, 0, sizeof(snd_step));
	nsteps = 0;
	for (id = 0; id < MAX_SCOREBOARD; id++)
		slots[id].zoomkey = 0;		// the client clears its zoom on a new map
	memset (wmodel, 0, sizeof(wmodel));
	memset (drops, 0, sizeof(drops));		// the edicts went with the old level
	pickupsound = NULL;
	Mat_Clear ();
	if (!cs_wpn.value)
		return;
	{
		char	*txt = (char *)COM_LoadTempFile ("sound/materials.txt");

		if (txt)
			Con_DPrintf ("materials.txt: %d textures\n", Mat_Load (txt));
	}
	pickupsound = SV_CSPrecacheFile ("items/gunpickup2.wav", 1);
	for (id = 1; id < WPN_MAXID; id++)
	{
		w = Wpn_Def (id);
		if (!w || id == WPN_KNIFE)
			continue;
		// cstrike/models/w_<weapon>.mdl, or cstrike/models/mdl/w_<weapon>.mdl
		sprintf (name, "models/w_%s.mdl", SV_CSViewModelFile (w));
		wmodel[id] = SV_CSPrecacheFile (name, 0);
		if (!wmodel[id])
		{
			sprintf (name, "models/mdl/w_%s.mdl", SV_CSViewModelFile (w));
			wmodel[id] = SV_CSPrecacheFile (name, 0);
		}
	}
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
	SV_CSPrecacheCommon ();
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

// .weaponframe (one byte): bit 7 = silencer on, bits 6..3 event counter, bits 2..0 what happened.  gl_studio.c decodes it.
#define CSANIM_DRAW			0
#define CSANIM_FIRE			1
#define CSANIM_RELOAD		2
#define CSANIM_SHELL_END	3
#define CSANIM_ATTACH		4
#define CSANIM_DETACH		5
#define CSANIM_SHELL_START	6
#define CSANIM_SHELL_INSERT	7

static void SV_CSAnim (wslot_t *s, int trig)
{
	s->animctr = (s->animctr + 1) & 15;
	s->animframe = (s->animctr << 3) | (trig & 7);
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
	char	**set;

	if (id <= 0 || id >= WPN_MAXID)
		return;
	set = snd_fire[id];
	if (s->p.mode[id] & WPN_MODE_SILENCED)
	{
		if (snd_firesil[id][0])
			set = snd_firesil[id];
	}
	else if (!snd_fire[id][0] && snd_firesil[id][0])
		set = snd_firesil[id];		// only the silenced files exist: better than silence
	if (!set[0])
		return;
	n = set[1] ? 2 : 1;
	s->sndalt = (s->sndalt + 1) % n;
	SV_CSPlay (ent, 1, set[s->sndalt]);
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

static void SV_CSDryFire (edict_t *ent, wslot_t *s, const wpn_def_t *w, float now)
{
	int		pistol;

	if (now < s->drynext || now < s->p.nextattack)
		return;
	s->drynext = now + 0.3f;
	pistol = (w->id == WPN_P228 || w->id == WPN_ELITE || w->id == WPN_FIVESEVEN ||
			  w->id == WPN_USP || w->id == WPN_GLOCK18 || w->id == WPN_DEAGLE);
	SV_CSPlay (ent, 1, snd_dry[pistol ? 0 : 1]);
}

// running on the ground (walking slower than 150 units/s and ducking are silent, as in CS)
static void SV_CSFootstep (edict_t *ent, wslot_t *s, const wpn_input_t *in, float now)
{
	if (!cs_footsteps.value || !nsteps)
		return;
	if ((int)ent->v.movetype != MOVETYPE_WALK || !in->onground || in->ducking || in->speed2d < 150.0f)
		return;
	if (now < s->nextstep)
		return;
	s->nextstep = now + (in->speed2d >= 200.0f ? 0.3f : 0.4f);
	s->stepidx = (s->stepidx + 1) % nsteps;
	SV_StartSound (ent, 4, snd_step[s->stepidx], 128, 1.0f);		// CHAN_BODY, half volume
}

// what the client should zoom to for a weapon and zoom level (stock CS 1.6: AWP 40/10, other snipers 40/15, SG552 55)
static int SV_CSZoomFov (int weapon, int level)
{
	if (level <= 0)
		return 0;
	if (weapon == WPN_SG552)
		return 55;
	if (weapon == WPN_AWP)
		return level == 1 ? 40 : 10;
	return level == 1 ? 40 : 15;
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

static void SV_CSDecalEffect (vec3_t pos, vec3_t normal)
{
	int		i, c;

	if (sv.datagram.cursize > sv.datagram.maxsize - 24)
		return;
	MSG_WriteByte (&sv.datagram, svc_temp_entity);
	MSG_WriteByte (&sv.datagram, TE_CSDECAL);
	for (i = 0; i < 3; i++)
		MSG_WriteCoord (&sv.datagram, pos[i]);
	for (i = 0; i < 3; i++)
	{
		c = (int)(normal[i] * 127.0f);
		MSG_WriteChar (&sv.datagram, c > 127 ? 127 : (c < -127 ? -127 : c));
	}
}

/*
==================
Surface under a ray: walks the world nodes like R_RecursiveLightPoint and returns the first face the ray crosses.
==================
*/
static msurface_t *SV_CSSurfaceAt (mnode_t *node, vec3_t start, vec3_t end)
{
	float		front, back, frac;
	int			side, i, s, t, ds, dt;
	mplane_t	*plane;
	vec3_t		mid;
	msurface_t	*surf, *r;
	mtexinfo_t	*tex;

	if (node->contents < 0)
		return NULL;
	plane = node->plane;
	front = DotProduct (start, plane->normal) - plane->dist;
	back = DotProduct (end, plane->normal) - plane->dist;
	side = front < 0;
	if ((back < 0) == side)
		return SV_CSSurfaceAt (node->children[side], start, end);
	frac = front / (front - back);
	mid[0] = start[0] + (end[0] - start[0]) * frac;
	mid[1] = start[1] + (end[1] - start[1]) * frac;
	mid[2] = start[2] + (end[2] - start[2]) * frac;

	r = SV_CSSurfaceAt (node->children[side], start, mid);
	if (r)
		return r;

	surf = sv.worldmodel->surfaces + node->firstsurface;
	for (i = 0; i < node->numsurfaces; i++, surf++)
	{
		tex = surf->texinfo;
		s = DotProduct (mid, tex->vecs[0]) + tex->vecs[0][3];
		t = DotProduct (mid, tex->vecs[1]) + tex->vecs[1][3];
		if (s < surf->texturemins[0] || t < surf->texturemins[1])
			continue;
		ds = s - surf->texturemins[0];
		dt = t - surf->texturemins[1];
		if (ds > surf->extents[0] || dt > surf->extents[1])
			continue;
		return surf;
	}
	return SV_CSSurfaceAt (node->children[!side], mid, end);
}

// material at the point where a bullet hit the world: the ray runs a little past the hit so it crosses the face
static char SV_CSMaterialAt (vec3_t from, vec3_t hit, vec3_t dir)
{
	vec3_t		end;
	msurface_t	*surf;

	if (!sv.worldmodel || !sv.worldmodel->nodes)
		return MAT_CONCRETE;
	VectorMA (hit, 2.0f, dir, end);
	surf = SV_CSSurfaceAt (sv.worldmodel->nodes, from, end);
	if (!surf || !surf->texinfo || !surf->texinfo->texture)
		return MAT_CONCRETE;
	return Mat_Find (surf->texinfo->texture->name);
}

/*
==================
One bullet: trace, damage what it hits, and for walls try to pass through (up to 4 walls).
==================
*/
static void SV_CSBullet (edict_t *attacker, const wpn_def_t *w, vec3_t start, vec3_t dir, float dmgscale)
{
	float	power = 1.0f, travelled = 0, left, powscale, dmgmod;
	int		walls, step;
	char	mat;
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
			SV_CSDamageEntity (attacker, tr.ent, w, travelled, power * dmgscale, tr.endpos);
			break;			// bullets stop in bodies
		}

		SV_CSGunshotEffect (tr.endpos);
		if (tr.ent == sv.edicts)
			SV_CSDecalEffect (tr.endpos, tr.plane.normal);		// bullet hole in the world
		if (w->penetration <= 0 || walls >= w->penetration)
			break;					// the weapon's wall count is used up
		mat = (tr.ent == sv.edicts) ? SV_CSMaterialAt (org, tr.endpos, dir) : MAT_CONCRETE;
		// find where the wall ends along the line
		for (step = 1; step <= 64; step++)
		{
			VectorMA (tr.endpos, (float)step, dir, p);
			if (SV_PointContents (p) != CONTENTS_SOLID)
				break;
		}
		if (step > 64)
			break;
		Mat_Params (mat, &powscale, &dmgmod);
		power = Wpn_PenetrateMat (w, power, (float)step, powscale, dmgmod);
		if (power <= 0.05f)
			break;
		travelled += (float)step;
		VectorMA (tr.endpos, (float)step + 0.5f, dir, org);
	}
}

// one shot of a trigger pull or a burst: bullets, punch, animation, sound
static void SV_CSFireShot (edict_t *ent, wslot_t *s, const wpn_def_t *w, const wpn_shot_t *shot)
{
	vec3_t	start;
	int		i;

	VectorAdd (ent->v.origin, ent->v.view_ofs, start);
	for (i = 0; i < shot->count; i++)
		SV_CSBullet (ent, w, start, (float *)shot->dir[i], shot->dmgscale);
	ent->v.punchangle[0] = s->p.punch[0];
	ent->v.punchangle[1] = s->p.punch[1];
	SV_CSAnim (s, CSANIM_FIRE);
	SV_CSSoundFire (ent, s);
}

// turns the next pending weapon event (silencer, shotgun phases) into an animation trigger and a sound; one per frame
static void SV_CSDispatchEvent (edict_t *ent, wslot_t *s)
{
	unsigned int	ev = s->p.events, bit;
	int				id = s->p.weapon;

	if (!ev)
		return;
	bit = ev & (~ev + 1u);			// lowest set bit
	s->p.events &= ~bit;
	switch (bit)
	{
	case WPN_EV_ATTACH:		SV_CSAnim (s, CSANIM_ATTACH);		break;
	case WPN_EV_DETACH:		SV_CSAnim (s, CSANIM_DETACH);		break;
	case WPN_EV_SHELL_START:	SV_CSAnim (s, CSANIM_SHELL_START);	break;
	case WPN_EV_SHELL_INSERT:
		SV_CSAnim (s, CSANIM_SHELL_INSERT);
		if (id > 0 && id < WPN_MAXID)
			SV_CSPlay (ent, 3, snd_insert[id]);
		break;
	case WPN_EV_SHELL_END:
		SV_CSAnim (s, CSANIM_SHELL_END);
		if (id > 0 && id < WPN_MAXID)
			SV_CSPlay (ent, 3, snd_pump[id]);
		break;
	default:							break;
	}
}

/*
==================
Dropped weapons
==================
*/
static void SV_CSTell (int clientnum, char *text)
{
	client_t	*old = host_client;

	host_client = svs.clients + clientnum;
	SV_ClientPrintf ("%s", text);
	host_client = old;
}

static void SV_CSRemoveDrop (csdrop_t *d)
{
	if (d->ent && !d->ent->free)
		ED_Free (d->ent);
	d->ent = NULL;
}

static csdrop_t *SV_CSNewDrop (void)
{
	int		i, oldest = 0;

	for (i = 0; i < MAX_CSDROPS; i++)
	{
		if (drops[i].ent && drops[i].ent->free)
			drops[i].ent = NULL;		// removed by someone else
		if (!drops[i].ent)
			return &drops[i];
		if (drops[i].born < drops[oldest].born)
			oldest = i;
	}
	SV_CSRemoveDrop (&drops[oldest]);	// full: the oldest one goes
	return &drops[oldest];
}

/*
Spawns a weapon in the world at `org` with `vel`. Returns 0 if it could not (no edict room or unknown weapon).
*/
static int SV_CSSpawnDrop (int id, int clip, int ammo, int owner, vec3_t org, vec3_t vel)
{
	csdrop_t	*d;
	edict_t		*e;
	long		off;

	if (!Wpn_Def (id) || sv.num_edicts >= MAX_EDICTS - 8)
		return 0;
	d = SV_CSNewDrop ();
	e = ED_Alloc ();
	e->v.movetype = MOVETYPE_TOSS;
	e->v.solid = SOLID_NOT;
	VectorCopy (org, e->v.origin);
	VectorCopy (vel, e->v.velocity);
	e->v.avelocity[1] = 240;
	if (wmodel[id])
	{
		off = (long)(wmodel[id] - pr_strings);
		if (off > 0 && off <= 0x7fffffff)
		{
			e->v.model = (int)off;
			e->v.modelindex = SV_ModelIndex (wmodel[id]);
		}
	}
	VectorSet (e->v.mins, -16, -16, 0);
	VectorSet (e->v.maxs, 16, 16, 8);
	SV_LinkEdict (e, false);

	d->ent = e;
	d->weapon = id;
	d->clip = clip;
	d->ammo = ammo;
	d->owner = owner;
	d->locktime = (float)sv.time + (owner >= 0 ? CSDROP_OWNERLOCK : 0);
	d->born = (float)sv.time;
	return 1;
}

/*
Takes weapon `id` out of the player's hands and throws it forward. Returns 1 if something was dropped.
*/
static int SV_CSThrow (edict_t *ent, int clientnum, wslot_t *s, int id, float speed)
{
	int			clip, ammo;
	vec3_t		fwd, right, up, eye, end, vel;
	trace_t		tr;

	if (!Wpn_Drop (&s->p, id, (float)sv.time, &clip, &ammo))
		return 0;
	AngleVectors (ent->v.v_angle, fwd, right, up);
	VectorAdd (ent->v.origin, ent->v.view_ofs, eye);
	VectorMA (eye, 24, fwd, end);
	tr = SV_Move (eye, vec3_origin, vec3_origin, end, MOVE_NOMONSTERS, ent);	// do not start inside a wall
	VectorScale (fwd, speed, vel);
	VectorAdd (vel, ent->v.velocity, vel);
	vel[2] += 80;
	if (!SV_CSSpawnDrop (id, clip, ammo, clientnum, tr.endpos, vel))
	{
		Wpn_Pickup (&s->p, id, clip, ammo);		// no room in the world: keep it
		return 0;
	}
	s->reloading = 0;
	return 1;
}

static void SV_CSDropOnDeath (edict_t *ent, int clientnum, wslot_t *s)
{
	int		id, n, clip, ammo;
	vec3_t	vel;

	for (n = 1; n <= 2; n++)				// primary, then pistol
	{
		id = Wpn_InSlot (&s->p, n);
		if (!id)
			continue;
		vel[0] = Wpn_RandSigned (&s->seed) * 60;
		vel[1] = Wpn_RandSigned (&s->seed) * 60;
		vel[2] = 120;
		Wpn_Drop (&s->p, id, (float)sv.time, &clip, &ammo);
		SV_CSSpawnDrop (id, clip, ammo, -1, ent->v.origin, vel);
	}
}

static void SV_CSTakeDrop (edict_t *ent, int clientnum, wslot_t *s, csdrop_t *d)
{
	char	text[64];

	if (!Wpn_Pickup (&s->p, d->weapon, d->clip, d->ammo))
		return;
	sprintf (text, "You got the %s\n", Wpn_Def (d->weapon)->name + 7);
	SV_CSTell (clientnum, text);
	if (pickupsound)
		SV_StartSound (ent, CSCHAN_ITEM, pickupsound, 255, CSATTN_NORM);
	SV_CSRemoveDrop (d);
}

/*
Walk-over pickup: only into a free slot.
*/
static void SV_CSPickupScan (edict_t *ent, int clientnum, wslot_t *s)
{
	int		i;
	float	dx, dy, dz;
	csdrop_t	*d;

	for (i = 0; i < MAX_CSDROPS; i++)
	{
		d = &drops[i];
		if (!d->ent)
			continue;
		if (d->ent->free)
		{
			d->ent = NULL;
			continue;
		}
		if (d->owner == clientnum && (float)sv.time < d->locktime)
			continue;
		dx = d->ent->v.origin[0] - ent->v.origin[0];
		dy = d->ent->v.origin[1] - ent->v.origin[1];
		dz = d->ent->v.origin[2] - ent->v.origin[2];
		if (dx * dx + dy * dy > CSDROP_RADIUS * CSDROP_RADIUS || dz > 40 || dz < -64)
			continue;
		if (Wpn_InSlot (&s->p, Wpn_Slot (d->weapon)))
			continue;			// slot taken: use cs_pickup to swap
		SV_CSTakeDrop (ent, clientnum, s, d);
	}
}

static void SV_CSInitLoadout (edict_t *ent, wslot_t *s)
{
	unsigned int seed = s->seed;
	int zoomkey = s->zoomkey;

	memset (s, 0, sizeof(*s));
	s->zoomkey = zoomkey;		// what the client has is still what the client has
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
	float			now;

	if (!cs_wpn.value || clientnum < 0 || clientnum >= MAX_SCOREBOARD)
		return;
	s = &slots[clientnum];
	now = (float)sv.time;

	if (ent->v.health <= 0)
	{
		if (s->init && !s->dead)
			SV_CSDropOnDeath (ent, clientnum, s);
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

	SV_CSFootstep (ent, s, &in, now);
	Wpn_Think (&s->p, now);
	if (s->wantreload)
	{
		Wpn_Reload (&s->p, now);
		s->wantreload = 0;
	}
	if (in.attack && w->clipsize > 0 && s->p.clip[w->id] <= 0 && s->p.reloaddone <= 0)
	{
		if (!Wpn_Reload (&s->p, now))	// auto reload on an empty magazine; nothing to load it with: click
			SV_CSDryFire (ent, s, w, now);
	}
	// shotguns announce their reload phases as events; every other weapon has one reload animation
	if (s->p.reloaddone > 0 && !s->reloading && !Wpn_IsShotgun (w))
	{
		SV_CSAnim (s, CSANIM_RELOAD);
		SV_CSSoundReload (s, now);
	}
	s->reloading = s->p.reloaddone > 0;
	SV_CSSoundPending (ent, s, now);
	SV_CSDispatchEvent (ent, s);		// a shot below overrides the animation of an event of the same frame

	if (Wpn_BurstShot (&s->p, &in, now, &s->seed, &shot))
		SV_CSFireShot (ent, s, w, &shot);
	else if (Wpn_PrimaryAttack (&s->p, &in, now, &s->seed, &shot))
		SV_CSFireShot (ent, s, w, &shot);

	SV_CSPickupScan (ent, clientnum, s);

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

	int				key = 0, fov = 0, overlay = 0;
	client_t		*c;
	char			cmd[48];

	if (n < 0 || n >= MAX_SCOREBOARD)
		return;
	s = &slots[n];

	// scope: tell the client when the zoom changed (dead or CS weapons off = no zoom)
	if (cs_wpn.value && s->init && ent->v.health > 0 && s->p.scoped > 0)
	{
		key = s->p.weapon * 4 + s->p.scoped;
		fov = SV_CSZoomFov (s->p.weapon, s->p.scoped);
		overlay = s->p.weapon != WPN_SG552;		// the SG552 only zooms, no black mask
	}
	if (key != s->zoomkey)
	{
		c = &svs.clients[n];
		if (c->active && c->message.cursize + 48 < c->message.maxsize)
		{
			sprintf (cmd, "cs_zoomfov %d;cs_zoomscope %d\n", fov, overlay);
			MSG_WriteByte (&c->message, svc_stufftext);
			MSG_WriteString (&c->message, cmd);
			s->zoomkey = key;
		}
	}

	if (!cs_wpn.value || !s->init || ent->v.health <= 0)
		return;
	w = Wpn_Def (s->p.weapon);
	if (!w)
		return;

	SV_CSSetViewModel (ent, s);
	// with a view model the frame byte is the animation trigger; without one nothing is drawn anyway
	ent->v.weaponframe = viewmodel[s->p.weapon] ?
			s->animframe | ((s->p.mode[s->p.weapon] & WPN_MODE_SILENCED) ? 128 : 0) : 0;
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
	int		r, id;

	if (!s)
		return;
	id = s->p.weapon;
	r = Wpn_Secondary (&s->p, (float)sv.time);	// zoom, silencer or burst, whatever the weapon in hand has
	if (r == WPN_SEC_BURST)
	{
		if (s->p.mode[id] & WPN_MODE_BURST)
			SV_ClientPrintf ("Switched to Burst-Fire mode\n");
		else
			SV_ClientPrintf (id == WPN_FAMAS ? "Switched to Full Auto mode\n" : "Switched to Semi-Auto mode\n");
	}
}


static void CS_Drop_f (void)
{
	wslot_t	*s = SV_CSCmdSlot ();
	edict_t	*ent;
	int		id;

	if (!s)
		return;
	ent = host_client->edict;
	if (ent->v.health <= 0)
		return;
	id = Cmd_Argc () > 1 ? SV_CSWeaponFromArg (Cmd_Argv (1)) : s->p.weapon;
	if (id == WPN_KNIFE || !id)
	{
		SV_ClientPrintf ("You cannot drop that\n");
		return;
	}
	if (!s->p.has[id])
	{
		SV_ClientPrintf ("cs_drop: you do not have that weapon\n");
		return;
	}
	SV_CSThrow (ent, host_client - svs.clients, s, id, 220);
}

/*
cs_pickup: take the nearest dropped weapon in reach; if the slot is taken, the carried weapon in it is thrown first.
*/
static void CS_Pickup_f (void)
{
	wslot_t	*s = SV_CSCmdSlot ();
	edict_t	*ent;
	csdrop_t	*d, *best = NULL;
	float	dx, dy, dz, dist, bestdist = 1e9f;
	int		i, n, cur, clip, ammo, cn;

	if (!s)
		return;
	ent = host_client->edict;
	cn = host_client - svs.clients;
	if (ent->v.health <= 0)
		return;
	for (i = 0; i < MAX_CSDROPS; i++)
	{
		d = &drops[i];
		if (!d->ent || d->ent->free)
			continue;
		dx = d->ent->v.origin[0] - ent->v.origin[0];
		dy = d->ent->v.origin[1] - ent->v.origin[1];
		dz = d->ent->v.origin[2] - ent->v.origin[2];
		if (dz > 48 || dz < -72)
			continue;
		dist = dx * dx + dy * dy;
		if (dist > CSDROP_SWAPRADIUS * CSDROP_SWAPRADIUS || dist >= bestdist)
			continue;
		best = d;
		bestdist = dist;
	}
	if (!best)
		return;
	cur = Wpn_InSlot (&s->p, Wpn_Slot (best->weapon));
	if (!cur)
	{
		SV_CSTakeDrop (ent, cn, s, best);
		return;
	}
	// swap: throw what is in the slot (to where it can be seen), take the other
	n = best->weapon;
	clip = best->clip;
	ammo = best->ammo;
	SV_CSRemoveDrop (best);
	SV_CSThrow (ent, cn, s, cur, 120);
	if (!Wpn_Pickup (&s->p, n, clip, ammo))
	{
		SV_CSSpawnDrop (n, clip, ammo, -1, ent->v.origin, vec3_origin);	// should not happen; do not lose it
		return;
	}
	SV_CSTell (cn, "You got the weapon\n");
	if (pickupsound)
		SV_StartSound (ent, CSCHAN_ITEM, pickupsound, 255, CSATTN_NORM);
	Wpn_Select (&s->p, n, (float)sv.time);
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
	Cvar_RegisterVariable (&cs_footsteps);
	Cmd_AddCommand ("cs_give", CS_Give_f);
	Cmd_AddCommand ("cs_use", CS_Use_f);
	Cmd_AddCommand ("cs_reload", CS_Reload_f);
	Cmd_AddCommand ("cs_scope", CS_Scope_f);
	Cmd_AddCommand ("cs_weapons", CS_Weapons_f);
	Cmd_AddCommand ("cs_drop", CS_Drop_f);
	Cmd_AddCommand ("cs_pickup", CS_Pickup_f);
}
