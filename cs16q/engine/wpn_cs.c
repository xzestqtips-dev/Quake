/*
 * wpn_cs.c - Counter-Strike 1.6 weapon logic. See wpn_cs.h. No engine dependencies.
 */
#include <math.h>
#include <string.h>
#include "wpn_cs.h"

/* accuracy models */
#define ACC_SHOTS 0   /* rifles/SMGs: shots^3 / acc_div + acc_base, grows while firing, capped at acc_max */
#define ACC_TIME  1   /* pistols/snipers: accuracy falls when firing faster than acc_div seconds, recovers when slower */

typedef struct { float power, distance; } wpn_ammoinfo_t;
static const wpn_ammoinfo_t ammoinfo[AMMO_MAXTYPES] = {
	{ 0, 0 },        /* none */
	{ 45, 8000 },    /* .338 magnum */
	{ 39, 5000 },    /* 7.62 NATO */
	{ 35, 4000 },    /* 5.56 NATO box */
	{ 35, 4000 },    /* 5.56 NATO */
	{ 0, 0 },        /* buckshot */
	{ 15, 500 },     /* .45 ACP */
	{ 30, 2000 },    /* 5.7mm */
	{ 30, 1000 },    /* .50 AE */
	{ 25, 800 },     /* .357 SIG */
	{ 21, 800 }      /* 9mm */
};

/* shotgun reload phases (start, per shell, finish) and burst timing; approximations of the stock numbers */
typedef struct { int id; float start, insert, end; } wpn_shell_t;
static const wpn_shell_t shells[] = {
	{ WPN_M3,     0.55f, 0.45f, 0.75f },
	{ WPN_XM1014, 0.55f, 0.30f, 0.75f }
};

static const wpn_shell_t *shell_of(int id)
{
	int i;
	for (i = 0; i < (int)(sizeof(shells) / sizeof(shells[0])); i++)
		if (shells[i].id == id)
			return &shells[i];
	return 0;
}

#define BURST_SHOTS    3
#define BURST_GAP      0.055f   /* between the shots of a burst */
#define BURST_COOLDOWN 0.5f     /* after the last one */

static int can_burst(int id) { return id == WPN_GLOCK18 || id == WPN_FAMAS; }
static int can_silence(int id) { return id == WPN_USP || id == WPN_M4A1; }

static const int ammo_default[AMMO_MAXTYPES] = { 0, 30, 90, 200, 90, 32, 100, 100, 35, 52, 120 };

/* extra per-weapon fields kept next to the public table */
typedef struct { wpn_def_t d; int accmode; } wpn_row_t;

static const wpn_row_t table[] = {
 { { WPN_KNIFE, "weapon_knife", AMMO_NONE, 0, 0, 1, 1, 15, 1.7f, 1.0f, 0.4f, 0, 1.0f, 250, 0, 0, 48,
     0,0, 0,0, 0,0, 0,0, 1, 0, 1, 0 }, ACC_SHOTS },
 { { WPN_USP, "weapon_usp", AMMO_45ACP, 12, 100, 0, 1, 34, 1.0f, 0.79f, 0.15f, 2.7f, 1.0f, 250, 0, 1, 8192,
     1.3f,-1.3f, 0.25f,-0.25f, 0.15f,-0.15f, 0.075f,-0.075f, 0.3f, 0.6f, 0.92f, 2.0f }, ACC_TIME },
 { { WPN_GLOCK18, "weapon_glock18", AMMO_9MM, 20, 120, 0, 1, 25, 1.5f, 0.75f, 0.2f, 2.2f, 1.0f, 250, 0, 1, 8192,
     1.0f,-1.0f, 0.165f,-0.165f, 0.1f,-0.1f, 0.095f,-0.095f, 0.325f, 0.6f, 0.9f, 1.8f }, ACC_TIME },
 { { WPN_DEAGLE, "weapon_deagle", AMMO_50AE, 7, 35, 0, 1, 54, 1.7f, 0.81f, 0.225f, 2.2f, 1.0f, 250, 0, 2, 8192,
     1.5f,-1.5f, 0.25f,-0.25f, 0.115f,-0.115f, 0.08f,-0.08f, 0.35f, 0.55f, 0.9f, 3.0f }, ACC_TIME },
 { { WPN_MP5N, "weapon_mp5navy", AMMO_9MM, 30, 120, 1, 1, 26, 1.25f, 0.84f, 0.075f, 2.63f, 1.0f, 250, 0, 1, 8192,
     0.2f,0.2f, 0.03f,0.07f, 0.0f,0.04f, 0.0f,0.04f, 220.1f, 0.45f, 0.75f, 1.0f }, ACC_SHOTS },
 { { WPN_AK47, "weapon_ak47", AMMO_762NATO, 30, 90, 1, 1, 36, 1.55f, 0.98f, 0.0955f, 2.45f, 1.0f, 221, 0, 2, 8192,
     0.04f,0.4f, 0.04f,0.07f, 0.0f,0.0275f, 0.0f,0.0275f, 200.0f, 0.35f, 1.25f, 2.0f }, ACC_SHOTS },
 { { WPN_M4A1, "weapon_m4a1", AMMO_556NATO, 30, 90, 1, 1, 32, 1.4f, 0.97f, 0.0875f, 3.05f, 1.0f, 230, 0, 2, 8192,
     0.035f,0.4f, 0.035f,0.07f, 0.0f,0.02f, 0.0f,0.02f, 220.0f, 0.3f, 1.0f, 1.8f }, ACC_SHOTS },
 { { WPN_SCOUT, "weapon_scout", AMMO_762NATO, 10, 90, 0, 1, 75, 1.7f, 0.98f, 1.25f, 2.0f, 1.0f, 260, 220, 3, 8192,
     0.2f,0.0f, 0.07f,0.0f, 0.007f,0.0f, 0.0f,0.0f, 1.0f, 0.0f, 0.0f, 2.0f }, ACC_SHOTS },
 { { WPN_AWP, "weapon_awp", AMMO_338MAG, 10, 30, 0, 1, 115, 1.95f, 0.99f, 1.455f, 2.5f, 1.0f, 210, 150, 3, 8192,
     0.85f,0.0f, 0.25f,0.0f, 0.001f,0.0f, 0.0f,0.0f, 1.0f, 0.0f, 0.0f, 3.0f }, ACC_SHOTS },
 { { WPN_M3, "weapon_m3", AMMO_BUCKSHOT, 8, 32, 0, 9, 20, 1.0f, 0.70f, 0.875f, 0.55f, 1.0f, 230, 0, 0, 3000,
     0.0675f,0.0f, 0.0675f,0.0f, 0.0675f,0.0f, 0.0675f,0.0f, 1.0f, 0.0f, 0.0f, 4.0f }, ACC_SHOTS },
 { { WPN_P228, "weapon_p228", AMMO_357SIG, 13, 52, 0, 1, 32, 1.25f, 0.8f, 0.2f, 2.7f, 1.0f, 250, 0, 1, 8192,
     1.5f,-1.5f, 0.255f,-0.255f, 0.15f,-0.15f, 0.075f,-0.075f, 0.325f, 0.6f, 0.9f, 2.0f }, ACC_TIME },
 { { WPN_FIVESEVEN, "weapon_fiveseven", AMMO_57MM, 20, 100, 0, 1, 20, 1.5f, 0.885f, 0.15f, 2.7f, 1.0f, 250, 0, 1, 8192,
     1.5f,-1.5f, 0.255f,-0.255f, 0.15f,-0.15f, 0.075f,-0.075f, 0.275f, 0.725f, 0.92f, 1.5f }, ACC_TIME },
 { { WPN_ELITE, "weapon_elite", AMMO_9MM, 30, 120, 0, 1, 36, 1.0f, 0.75f, 0.2f, 4.5f, 1.0f, 250, 0, 1, 8192,
     1.3f,-1.3f, 0.175f,-0.175f, 0.1f,-0.1f, 0.08f,-0.08f, 0.325f, 0.55f, 0.88f, 1.8f }, ACC_TIME },
 { { WPN_MAC10, "weapon_mac10", AMMO_45ACP, 30, 100, 1, 1, 29, 0.575f, 0.82f, 0.07f, 3.15f, 1.0f, 250, 0, 1, 8192,
     0.375f,0.0f, 0.03f,0.07f, 0.03f,0.0f, 0.03f,0.0f, 200.0f, 0.6f, 1.65f, 1.5f }, ACC_SHOTS },
 { { WPN_TMP, "weapon_tmp", AMMO_9MM, 30, 120, 1, 1, 20, 0.65f, 0.85f, 0.07f, 2.12f, 1.0f, 250, 0, 1, 8192,
     0.25f,0.0f, 0.03f,0.07f, 0.02f,0.0f, 0.02f,0.0f, 200.0f, 0.55f, 1.4f, 1.2f }, ACC_SHOTS },
 { { WPN_UMP45, "weapon_ump45", AMMO_45ACP, 25, 100, 1, 1, 30, 0.65f, 0.82f, 0.105f, 3.5f, 1.0f, 250, 0, 1, 8192,
     0.24f,0.0f, 0.04f,0.045f, 0.04f,0.0f, 0.04f,0.0f, 210.0f, 0.5f, 1.0f, 1.3f }, ACC_SHOTS },
 { { WPN_P90, "weapon_p90", AMMO_57MM, 50, 100, 1, 1, 21, 1.5f, 0.885f, 0.07f, 3.3f, 1.0f, 245, 0, 1, 8192,
     0.3f,0.0f, 0.115f,0.0f, 0.045f,0.0f, 0.045f,0.0f, 175.0f, 0.45f, 1.0f, 1.2f }, ACC_SHOTS },
 { { WPN_AUG, "weapon_aug", AMMO_556NATO, 30, 90, 1, 1, 32, 1.4f, 0.96f, 0.0825f, 3.3f, 1.0f, 240, 0, 2, 8192,
     0.035f,0.4f, 0.035f,0.07f, 0.0f,0.02f, 0.0f,0.02f, 215.0f, 0.3f, 1.0f, 1.6f }, ACC_SHOTS },
 { { WPN_SG552, "weapon_sg552", AMMO_556NATO, 30, 90, 1, 1, 33, 1.45f, 0.955f, 0.0825f, 3.0f, 1.0f, 235, 200, 2, 8192,
     0.035f,0.45f, 0.035f,0.075f, 0.0f,0.02f, 0.0f,0.02f, 220.0f, 0.3f, 1.0f, 1.7f }, ACC_SHOTS },
 { { WPN_GALIL, "weapon_galil", AMMO_556NATO, 35, 90, 1, 1, 30, 1.55f, 0.98f, 0.0875f, 2.45f, 1.0f, 240, 0, 2, 8192,
     0.04f,0.3f, 0.04f,0.07f, 0.0f,0.0375f, 0.0f,0.0375f, 200.0f, 0.35f, 1.25f, 1.8f }, ACC_SHOTS },
 { { WPN_FAMAS, "weapon_famas", AMMO_556NATO, 25, 90, 1, 1, 30, 1.4f, 0.96f, 0.0825f, 3.3f, 1.0f, 240, 0, 2, 8192,
     0.03f,0.3f, 0.03f,0.07f, 0.0f,0.02f, 0.0f,0.02f, 215.0f, 0.3f, 1.0f, 1.6f }, ACC_SHOTS },
 { { WPN_M249, "weapon_m249", AMMO_556NATOBOX, 100, 200, 1, 1, 32, 1.6f, 0.97f, 0.08f, 4.7f, 1.0f, 220, 0, 2, 8192,
     0.045f,0.5f, 0.045f,0.095f, 0.0f,0.03f, 0.0f,0.03f, 175.0f, 0.4f, 0.9f, 1.8f }, ACC_SHOTS },
 { { WPN_G3SG1, "weapon_g3sg1", AMMO_762NATO, 20, 90, 0, 1, 80, 1.65f, 0.98f, 0.25f, 3.5f, 1.0f, 210, 150, 3, 8192,
     0.45f,0.0f, 0.15f,0.0f, 0.04f,0.0f, 0.0f,0.0f, 1.0f, 0.0f, 0.0f, 2.2f }, ACC_SHOTS },
 { { WPN_SG550, "weapon_sg550", AMMO_556NATO, 30, 90, 0, 1, 70, 1.45f, 0.98f, 0.25f, 3.35f, 1.0f, 210, 150, 2, 8192,
     0.45f,0.0f, 0.15f,0.0f, 0.04f,0.0f, 0.0f,0.0f, 1.0f, 0.0f, 0.0f, 2.0f }, ACC_SHOTS },
 { { WPN_XM1014, "weapon_xm1014", AMMO_BUCKSHOT, 7, 32, 1, 6, 20, 1.0f, 0.70f, 0.25f, 0.55f, 1.0f, 240, 0, 0, 3000,
     0.0725f,0.0f, 0.0725f,0.0f, 0.0725f,0.0f, 0.0725f,0.0f, 1.0f, 0.0f, 0.0f, 3.0f }, ACC_SHOTS }
};
#define NUMROWS ((int)(sizeof(table) / sizeof(table[0])))

static const wpn_row_t *row_of(int id)
{
	int i;
	for (i = 0; i < NUMROWS; i++)
		if (table[i].d.id == id)
			return &table[i];
	return 0;
}

const wpn_def_t *Wpn_Def(int id)
{
	const wpn_row_t *r = row_of(id);
	return r ? &r->d : 0;
}

const wpn_def_t *Wpn_DefByName(const char *name)
{
	int i;
	if (!name)
		return 0;
	for (i = 0; i < NUMROWS; i++)
		if (!strcmp(table[i].d.name, name))
			return &table[i].d;
	return 0;
}

float Wpn_RandSigned(unsigned int *seed)
{
	/* xorshift32 */
	unsigned int x = *seed ? *seed : 0x9e3779b9u;
	x ^= x << 13; x ^= x >> 17; x ^= x << 5;
	*seed = x;
	return (float)(x >> 8) / 8388608.0f - 1.0f;
}

void Wpn_Reset(wpn_player_t *p)
{
	memset(p, 0, sizeof(*p));
}

int Wpn_Give(wpn_player_t *p, int id)
{
	const wpn_def_t *w = Wpn_Def(id);
	if (!w)
		return 0;
	p->has[id] = 1;
	p->clip[id] = w->clipsize;
	p->mode[id] = id == WPN_M4A1 ? WPN_MODE_SILENCED : 0;     /* the M4A1 starts with the silencer on */
	if (w->ammotype && p->ammo[w->ammotype] < ammo_default[w->ammotype])
		p->ammo[w->ammotype] = w->maxammo < ammo_default[w->ammotype] ? w->maxammo : ammo_default[w->ammotype];
	if (!p->weapon)
		p->weapon = id;
	return 1;
}

int Wpn_Slot(int id)
{
	switch (id)
	{
	case WPN_KNIFE:
		return 3;
	case WPN_P228: case WPN_ELITE: case WPN_FIVESEVEN: case WPN_USP: case WPN_GLOCK18: case WPN_DEAGLE:
		return 2;
	default:
		return Wpn_Def(id) ? 1 : 0;
	}
}

int Wpn_InSlot(const wpn_player_t *p, int slot)
{
	int id;
	for (id = 1; id < WPN_MAXID; id++)
		if (p->has[id] && Wpn_Slot(id) == slot)
			return id;
	return 0;
}

int Wpn_Select(wpn_player_t *p, int id, float now);

int Wpn_Drop(wpn_player_t *p, int id, float now, int *clip, int *ammo)
{
	const wpn_def_t *w = Wpn_Def(id);
	int other, shared = 0;

	if (!w || id == WPN_KNIFE || !p->has[id])
		return 0;
	for (other = 1; other < WPN_MAXID; other++)
	{
		const wpn_def_t *o = Wpn_Def(other);
		if (other != id && o && p->has[other] && o->ammotype == w->ammotype)
			shared = 1;
	}
	*clip = p->clip[id];
	*ammo = 0;
	if (w->ammotype && !shared)
	{
		*ammo = p->ammo[w->ammotype];
		p->ammo[w->ammotype] = 0;
	}
	p->has[id] = 0;
	p->clip[id] = 0;
	p->mode[id] = 0;                    /* silencer / burst state does not travel with the dropped weapon */
	if (p->weapon == id)
	{
		p->shell = 0;                   /* a shotgun reload in progress ends */
		p->shellnext = 0;
		int next = Wpn_InSlot(p, 1);
		if (!next) next = Wpn_InSlot(p, 2);
		if (!next) next = Wpn_InSlot(p, 3);
		p->weapon = 0;
		p->reloaddone = 0;
		p->scoped = 0;
		p->shotsfired = 0;
		p->accuracy = 0;
		if (next)
		{
			p->weapon = next;
			p->nextattack = now + Wpn_Def(next)->drawtime;
		}
	}
	return 1;
}

int Wpn_Pickup(wpn_player_t *p, int id, int clip, int ammo)
{
	const wpn_def_t *w = Wpn_Def(id);
	int slot = Wpn_Slot(id);

	if (!w || !slot || id == WPN_KNIFE || p->has[id] || Wpn_InSlot(p, slot))
		return 0;
	if (clip < 0) clip = 0;
	if (clip > w->clipsize) clip = w->clipsize;
	if (ammo < 0) ammo = 0;
	p->has[id] = 1;
	p->clip[id] = clip;
	if (w->ammotype)
	{
		p->ammo[w->ammotype] += ammo;
		if (p->ammo[w->ammotype] > w->maxammo)
			p->ammo[w->ammotype] = w->maxammo;
	}
	if (!p->weapon)
		p->weapon = id;
	return 1;
}

int Wpn_Select(wpn_player_t *p, int id, float now)
{
	const wpn_def_t *w = Wpn_Def(id);
	if (!w || id < 0 || id >= WPN_MAXID || !p->has[id])
		return 0;
	if (id == p->weapon)
		return 1;
	p->weapon = id;
	p->reloaddone = 0;
	p->shell = 0;
	p->burstleft = 0;
	p->events = 0;
	p->scoped = 0;
	p->shotsfired = 0;
	p->accuracy = 0;
	p->nextattack = now + w->drawtime;
	return 1;
}

static float accuracy_start(const wpn_row_t *r)
{
	return r->accmode == ACC_TIME ? r->d.acc_max : r->d.acc_base;
}

float Wpn_Spread(const wpn_player_t *p, const wpn_input_t *in)
{
	const wpn_def_t *w = Wpn_Def(p->weapon);
	float a, s;
	if (!w)
		return 0;
	a = p->accuracy;
	if (!in->onground)
		s = w->sp_air_base + w->sp_air_k * a;
	else if (in->speed2d > 140.0f)
		s = w->sp_move_base + w->sp_move_k * a;
	else if (in->ducking)
		s = w->sp_duck_base + w->sp_duck_k * a;
	else
		s = w->sp_stand_base + w->sp_stand_k * a;
	/* unscoped snipers are much less accurate */
	if (w->scopedspeed > 0 && p->scoped == 0)
		s += 0.08f;
	return s < 0 ? 0 : s;
}

static float mode_damage_scale(const wpn_player_t *p, int id)
{
	/* silenced USP 30 against 34 unsilenced; every other weapon's mode does not change its damage */
	if (id == WPN_USP && (p->mode[id] & WPN_MODE_SILENCED))
		return 30.0f / 34.0f;
	return 1.0f;
}

/* builds the shot and updates accuracy, punch, ammo and the fire delay; the caller has decided that the weapon fires */
static void fire_core(wpn_player_t *p, const wpn_row_t *r, const wpn_input_t *in, float now, unsigned int *seed, wpn_shot_t *shot)
{
	const wpn_def_t *w = &r->d;
	int i, k;
	float spread, dt;

	/* accuracy before this shot decides its spread */
	dt = now - p->lastfire;
	if (p->lastfire <= 0 || dt > 0.8f)
	{
		p->shotsfired = 0;
		p->accuracy = accuracy_start(r);
	}
	spread = Wpn_Spread(p, in);

	shot->count = w->pellets > WPN_MAXPELLETS ? WPN_MAXPELLETS : w->pellets;
	shot->spread = spread;
	shot->dmgscale = mode_damage_scale(p, w->id);
	for (i = 0; i < shot->count; i++)
	{
		float sx = spread * Wpn_RandSigned(seed), sy = spread * Wpn_RandSigned(seed);
		float len;
		for (k = 0; k < 3; k++)
			shot->dir[i][k] = in->forward[k] + sx * in->right[k] + sy * in->up[k];
		len = (float)sqrt(shot->dir[i][0] * shot->dir[i][0] + shot->dir[i][1] * shot->dir[i][1] + shot->dir[i][2] * shot->dir[i][2]);
		if (len > 0)
			for (k = 0; k < 3; k++)
				shot->dir[i][k] /= len;
	}

	/* update accuracy for the next shot */
	p->shotsfired++;
	if (r->accmode == ACC_SHOTS)
	{
		if (w->acc_max > 0)
		{
			float n = (float)p->shotsfired;
			p->accuracy = n * n * n / w->acc_div + w->acc_base;
			if (p->accuracy > w->acc_max)
				p->accuracy = w->acc_max;
		}
	}
	else if (p->lastfire > 0)
	{
		p->accuracy -= w->acc_div - dt;
		if (p->accuracy < w->acc_base)
			p->accuracy = w->acc_base;
		if (p->accuracy > w->acc_max)
			p->accuracy = w->acc_max;
	}

	/* view punch: pitch up, a little random yaw */
	p->punch[0] = -w->kick * (p->accuracy > 0 ? 1.0f : 0.5f);
	p->punch[1] = w->kick * 0.25f * Wpn_RandSigned(seed);

	if (w->clipsize > 0)
		p->clip[w->id]--;
	p->lastfire = now;
	p->nextattack = now + w->firedelay;
}

int Wpn_IsShotgun(const wpn_def_t *w)
{
	return w && w->pellets > 1 && shell_of(w->id) != 0;
}

void Wpn_ShellTimes(int id, float *start, float *insert, float *end)
{
	const wpn_shell_t *sh = shell_of(id);
	*start = sh ? sh->start : 0;
	*insert = sh ? sh->insert : 0;
	*end = sh ? sh->end : 0;
}

int Wpn_PrimaryAttack(wpn_player_t *p, const wpn_input_t *in, float now, unsigned int *seed, wpn_shot_t *shot)
{
	const wpn_row_t *r = row_of(p->weapon);
	const wpn_def_t *w;
	int held = p->firedown, burst;

	p->firedown = in->attack;
	shot->count = 0;
	shot->spread = 0;
	shot->dmgscale = 1.0f;
	if (!r || !in->attack)
		return 0;
	w = &r->d;
	burst = can_burst(w->id) && (p->mode[w->id] & WPN_MODE_BURST);
	if (now < p->nextattack || p->burstleft > 0)
		return 0;
	if (p->reloaddone > 0)
	{
		/* a shotgun can be fired between two shells; every other reload has to finish */
		if (!(p->shell == 2 && p->clip[w->id] > 0))
			return 0;
	}
	if ((!w->automatic || burst) && held)
		return 0;
	if (w->clipsize > 0 && p->clip[w->id] <= 0)
	{
		p->nextattack = now + 0.2f; /* dry fire click */
		return 0;
	}
	if (p->shell)                   /* the shot ends the shell reload */
	{
		p->shell = 0;
		p->reloaddone = 0;
	}

	fire_core(p, r, in, now, seed, shot);
	if (burst)
	{
		p->burstleft = BURST_SHOTS - 1;
		p->burstnext = now + BURST_GAP;
		p->nextattack = p->burstnext;
	}
	return 1;
}

int Wpn_BurstShot(wpn_player_t *p, const wpn_input_t *in, float now, unsigned int *seed, wpn_shot_t *shot)
{
	const wpn_row_t *r = row_of(p->weapon);

	shot->count = 0;
	shot->spread = 0;
	shot->dmgscale = 1.0f;
	if (p->burstleft <= 0)
		return 0;
	if (!r || p->reloaddone > 0 || (r->d.clipsize > 0 && p->clip[r->d.id] <= 0))
	{
		p->burstleft = 0;           /* out of ammo, or a reload cut it short */
		return 0;
	}
	if (now < p->burstnext)
		return 0;
	fire_core(p, r, in, now, seed, shot);
	p->burstleft--;
	if (p->burstleft > 0)
	{
		p->burstnext = now + BURST_GAP;
		p->nextattack = p->burstnext;
	}
	else
		p->nextattack = now + BURST_COOLDOWN;
	return 1;
}

int Wpn_Reload(wpn_player_t *p, float now)
{
	const wpn_def_t *w = Wpn_Def(p->weapon);
	if (!w || w->clipsize <= 0 || p->reloaddone > 0)
		return 0;
	if (p->clip[w->id] >= w->clipsize || p->ammo[w->ammotype] <= 0)
		return 0;
	p->burstleft = 0;
	if (Wpn_IsShotgun(w))
	{
		/* start animation, then one shell per insert, then the pump; Wpn_Think moves through the phases */
		const wpn_shell_t *sh = shell_of(w->id);
		p->shell = 1;
		p->shellnext = now + sh->start;
		p->reloaddone = p->shellnext;
		p->nextattack = p->shellnext;
		p->events |= WPN_EV_SHELL_START;
	}
	else
	{
		p->reloaddone = now + w->reloadtime;
		p->nextattack = p->reloaddone;
	}
	p->scoped = 0;
	p->shotsfired = 0;
	return 1;
}

void Wpn_Think(wpn_player_t *p, float now)
{
	const wpn_row_t *r = row_of(p->weapon);
	const wpn_def_t *w;
	const wpn_shell_t *sh;
	int need, take, guard;
	if (!r)
		return;
	w = &r->d;
	sh = shell_of(w->id);
	if (p->shell && !sh)
		p->shell = 0;               /* cannot happen with a consistent player; do not get stuck */
	for (guard = 0; p->shell && now >= p->shellnext && guard < 64; guard++)
	{
		if (p->shell == 3)          /* pump finished */
		{
			p->shell = 0;
			p->reloaddone = 0;
			p->accuracy = accuracy_start(r);
			break;
		}
		/* phase 1 (start) or 2 (a shell went in) is over: next shell, or finish */
		if (p->clip[w->id] < w->clipsize && p->ammo[w->ammotype] > 0)
		{
			p->clip[w->id]++;
			p->ammo[w->ammotype]--;
			p->shell = 2;
			p->shellnext += sh->insert;
			p->events |= WPN_EV_SHELL_INSERT;
			p->reloaddone = p->shellnext;
		}
		else
		{
			p->shell = 3;
			p->shellnext += sh->end;
			p->events |= WPN_EV_SHELL_END;
			p->reloaddone = p->shellnext;
			p->nextattack = p->shellnext;
		}
	}
	if (!p->shell && p->reloaddone > 0 && now >= p->reloaddone)
	{
		need = w->clipsize - p->clip[w->id];
		take = need < p->ammo[w->ammotype] ? need : p->ammo[w->ammotype];
		p->clip[w->id] += take;
		p->ammo[w->ammotype] -= take;
		p->reloaddone = 0;
		p->accuracy = accuracy_start(r);
	}
	/* automatic weapons: a pause resets the shot counter */
	if (p->lastfire > 0 && now - p->lastfire > 0.8f)
	{
		p->shotsfired = 0;
		p->accuracy = accuracy_start(r);
	}
}

int Wpn_Secondary(wpn_player_t *p, float now)
{
	const wpn_def_t *w = Wpn_Def(p->weapon);
	int id;

	if (!w)
		return WPN_SEC_NONE;
	id = w->id;
	if (w->scopedspeed > 0)
	{
		Wpn_Scope(p, now);
		return WPN_SEC_SCOPE;
	}
	if (can_silence(id))
	{
		if (p->reloaddone > 0 || p->burstleft > 0 || now < p->nextattack)
			return WPN_SEC_BUSY;
		p->mode[id] ^= WPN_MODE_SILENCED;
		p->events |= (p->mode[id] & WPN_MODE_SILENCED) ? WPN_EV_ATTACH : WPN_EV_DETACH;
		p->nextattack = now + (id == WPN_USP ? 3.13f : 2.0f);   /* the animation: no shooting while the silencer goes on or off */
		p->shotsfired = 0;
		return WPN_SEC_SILENCER;
	}
	if (can_burst(id))
	{
		if (p->burstleft > 0 || p->reloaddone > 0)
			return WPN_SEC_BUSY;
		p->mode[id] ^= WPN_MODE_BURST;
		if (now + 0.3f > p->nextattack)
			p->nextattack = now + 0.3f;
		return WPN_SEC_BURST;
	}
	return WPN_SEC_NONE;
}

int Wpn_Scope(wpn_player_t *p, float now)
{
	const wpn_def_t *w = Wpn_Def(p->weapon);
	if (!w || w->scopedspeed <= 0)
		return -1;
	if (p->reloaddone > 0)
		return p->scoped;
	p->scoped = (p->scoped + 1) % 3;
	if (now + 0.3f > p->nextattack)
		p->nextattack = now + 0.3f;
	return p->scoped;
}

float Wpn_MaxSpeed(const wpn_player_t *p)
{
	const wpn_def_t *w = Wpn_Def(p->weapon);
	if (!w)
		return 0;
	return (w->scopedspeed > 0 && p->scoped) ? w->scopedspeed : w->maxspeed;
}

float Wpn_RawDamage(const wpn_def_t *w, int hitgroup, float dist, float power)
{
	float d = w->damage * (float)pow(w->rangemod, dist / 500.0f) * power;
	switch (hitgroup)
	{
	case HITGROUP_HEAD:    d *= 4.0f;  break;
	case HITGROUP_STOMACH: d *= 1.25f; break;
	case HITGROUP_LEFTLEG:
	case HITGROUP_RIGHTLEG: d *= 0.75f; break;
	default: break;
	}
	return d;
}

void Wpn_ArmorDamage(float damage, float armorratio, float armor, int protects, float *health_damage, float *armor_loss)
{
	float ratio = armorratio * 0.5f, bonus = 0.5f, newdmg, loss;
	*health_damage = damage;
	*armor_loss = 0;
	if (!protects || armor <= 0)
		return;
	newdmg = damage * ratio;
	loss = (damage - newdmg) * bonus;
	if (loss > armor)
	{
		/* not enough armor: it all goes, and each point absorbed took 1/bonus points of damage (stock) */
		newdmg = damage - armor * (1.0f / bonus);
		loss = armor;
	}
	*health_damage = newdmg;
	*armor_loss = loss;
}

float Wpn_Penetrate(const wpn_def_t *w, float power, float thickness, int material_is_thin)
{
	/* simplified: the stock engine traces the exit point and scales by material and distance.
	 * Here a bullet passes a wall if it is thin enough for its ammo type and loses a fixed share of power. */
	float limit;
	if (w->penetration <= 0 || w->ammotype <= 0 || w->ammotype >= AMMO_MAXTYPES)
		return 0;
	limit = ammoinfo[w->ammotype].power * (material_is_thin ? 1.0f : 0.5f);
	if (thickness > limit)
		return 0;
	return power * (1.0f - 0.25f * (float)w->penetration * 0.5f - thickness / (limit * 4.0f));
}

float Wpn_PenetrateMat(const wpn_def_t *w, float power, float thickness, float powscale, float dmgmod)
{
	float limit;
	if (w->penetration <= 0 || w->ammotype <= 0 || w->ammotype >= AMMO_MAXTYPES)
		return 0;
	limit = ammoinfo[w->ammotype].power * powscale;
	if (thickness > limit)
		return 0;
	return power * dmgmod;
}
