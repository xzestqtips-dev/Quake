/* wpn_test.c - CS 1.6 weapon logic checks + fuzz under ASAN/UBSan. Usage: wpn_test [fuzz_steps] */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "wpn_cs.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define NEAR(a, b, e) CHECK(fabs((double)(a) - (double)(b)) <= (e))

static wpn_input_t stand(int attack)
{
	wpn_input_t in;
	memset(&in, 0, sizeof(in));
	in.forward[0] = 1; in.right[1] = -1; in.up[2] = 1;
	in.onground = 1;
	in.attack = attack;
	return in;
}

static void test_table(void)
{
	int i, n = 0;
	for (i = 1; i < WPN_MAXID; i++)
	{
		const wpn_def_t *w = Wpn_Def(i);
		if (!w) continue;
		n++;
		CHECK(w != NULL);
		if (!w) continue;
		CHECK(Wpn_DefByName(w->name) == w);
		CHECK(w->damage > 0 && w->firedelay > 0);
		CHECK(w->id == i);
		CHECK(w->clipsize <= 100 && w->maxammo >= 0);
	}
	CHECK(n == 25);                                     /* all CS 1.6 guns + knife (no grenades, C4) */
	CHECK(Wpn_Def(2) == NULL);
	CHECK(Wpn_DefByName("weapon_nothing") == NULL);
	NEAR(Wpn_Def(WPN_AK47)->maxspeed, 221, 0.01);
	NEAR(Wpn_Def(WPN_AWP)->scopedspeed, 150, 0.01);
}

static void test_fire_rate_and_ammo(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 1;
	const wpn_def_t *ak = Wpn_Def(WPN_AK47);
	float t = 1.0f;
	int shots = 0;
	Wpn_Reset(&p);
	CHECK(Wpn_Give(&p, WPN_AK47));
	CHECK(p.weapon == WPN_AK47 && p.clip[WPN_AK47] == 30 && p.ammo[AMMO_762NATO] == 90);
	CHECK(Wpn_PrimaryAttack(&p, &in, t, &seed, &s) == 1);
	CHECK(s.count == 1);
	/* too early */
	CHECK(Wpn_PrimaryAttack(&p, &in, t + ak->firedelay * 0.5f, &seed, &s) == 0);
	CHECK(Wpn_PrimaryAttack(&p, &in, t + ak->firedelay + 0.001f, &seed, &s) == 1);
	/* empty the magazine */
	shots = 2;
	for (t = 2.0f; shots < 60; t += ak->firedelay + 0.001f)
	{
		if (Wpn_PrimaryAttack(&p, &in, t, &seed, &s)) shots++;
		else break;
	}
	CHECK(shots == 30);
	CHECK(p.clip[WPN_AK47] == 0);
	/* reload */
	CHECK(Wpn_Reload(&p, t) == 1);
	CHECK(Wpn_Reload(&p, t) == 0);                       /* already reloading */
	CHECK(Wpn_PrimaryAttack(&p, &in, t + 0.1f, &seed, &s) == 0);
	Wpn_Think(&p, t + ak->reloadtime - 0.01f);
	CHECK(p.clip[WPN_AK47] == 0);
	Wpn_Think(&p, t + ak->reloadtime + 0.01f);
	CHECK(p.clip[WPN_AK47] == 30 && p.ammo[AMMO_762NATO] == 60);
	CHECK(Wpn_Reload(&p, t + 10) == 0);                  /* full */
}

static void test_semiauto(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 2;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_DEAGLE);
	CHECK(Wpn_PrimaryAttack(&p, &in, 1.0f, &seed, &s) == 1);
	CHECK(Wpn_PrimaryAttack(&p, &in, 2.0f, &seed, &s) == 0);   /* held: no second shot */
	in.attack = 0;
	Wpn_PrimaryAttack(&p, &in, 2.1f, &seed, &s);               /* release */
	in.attack = 1;
	CHECK(Wpn_PrimaryAttack(&p, &in, 2.2f, &seed, &s) == 1);
}

static void test_reload_partial_ammo(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 3;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_AWP);
	p.ammo[AMMO_338MAG] = 3;
	p.clip[WPN_AWP] = 0;
	CHECK(Wpn_PrimaryAttack(&p, &in, 1.0f, &seed, &s) == 0);   /* dry */
	CHECK(Wpn_Reload(&p, 2.0f) == 1);
	Wpn_Think(&p, 10.0f);
	CHECK(p.clip[WPN_AWP] == 3 && p.ammo[AMMO_338MAG] == 0);
	p.ammo[AMMO_338MAG] = 0;
	p.clip[WPN_AWP] = 2;
	CHECK(Wpn_Reload(&p, 11.0f) == 0);                          /* no reserve */
}

static void test_spread_states(void)
{
	wpn_player_t p; wpn_input_t in = stand(0);
	float st, mv, air, duck;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_AK47);
	p.accuracy = 0.35f;
	st = Wpn_Spread(&p, &in);
	in.speed2d = 200; mv = Wpn_Spread(&p, &in);
	in.speed2d = 0; in.onground = 0; air = Wpn_Spread(&p, &in);
	CHECK(st < mv && mv < air);
	NEAR(st, 0.0275f * 0.35f, 1e-5);
	NEAR(air, 0.04f + 0.4f * 0.35f, 1e-5);
	/* pistol: crouching is tighter than standing */
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_USP);
	p.accuracy = 0.92f;
	in = stand(0); st = Wpn_Spread(&p, &in);
	in.ducking = 1; duck = Wpn_Spread(&p, &in);
	CHECK(duck < st);
}

static void test_ak_spray_grows_then_caps(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 4;
	const wpn_def_t *ak = Wpn_Def(WPN_AK47);
	float t = 1.0f, last = 0;
	int i;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_AK47);
	for (i = 0; i < 30; i++, t += ak->firedelay + 0.001f)
	{
		CHECK(Wpn_PrimaryAttack(&p, &in, t, &seed, &s) == 1);
		CHECK(s.spread >= last - 1e-6);
		last = s.spread;
	}
	CHECK(p.accuracy <= ak->acc_max + 1e-6);
	/* a pause resets it */
	Wpn_Think(&p, t + 2.0f);
	CHECK(p.shotsfired == 0);
	NEAR(p.accuracy, ak->acc_base, 1e-5);
}

static void test_pistol_accuracy(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 5;
	float a1, a2, t = 1.0f;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_USP);
	Wpn_PrimaryAttack(&p, &in, t, &seed, &s);
	a1 = p.accuracy;
	/* mash: release and fire quickly */
	in.attack = 0; Wpn_PrimaryAttack(&p, &in, t + 0.1f, &seed, &s);
	in.attack = 1; Wpn_PrimaryAttack(&p, &in, t + 0.2f, &seed, &s);
	a2 = p.accuracy;
	CHECK(a2 < a1);
	CHECK(a2 >= Wpn_Def(WPN_USP)->acc_base - 1e-6);
}

static void test_shotgun_pellets(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 6;
	int i;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_M3);
	CHECK(Wpn_PrimaryAttack(&p, &in, 1.0f, &seed, &s) == 1);
	CHECK(s.count == 9);
	for (i = 0; i < s.count; i++)
	{
		float l = s.dir[i][0] * s.dir[i][0] + s.dir[i][1] * s.dir[i][1] + s.dir[i][2] * s.dir[i][2];
		NEAR(l, 1.0, 1e-4);
		CHECK(s.dir[i][0] > 0.9f);
	}
	CHECK(p.clip[WPN_M3] == 7);                       /* one shell per trigger pull */
}

static void test_scope_and_speed(void)
{
	wpn_player_t p;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_AWP);
	NEAR(Wpn_MaxSpeed(&p), 210, 0.01);
	CHECK(Wpn_Scope(&p, 1.0f) == 1);
	NEAR(Wpn_MaxSpeed(&p), 150, 0.01);
	CHECK(Wpn_Scope(&p, 2.0f) == 2);
	CHECK(Wpn_Scope(&p, 3.0f) == 0);
	NEAR(Wpn_MaxSpeed(&p), 210, 0.01);
	Wpn_Give(&p, WPN_AK47);
	Wpn_Select(&p, WPN_AK47, 4.0f);
	CHECK(Wpn_Scope(&p, 5.0f) == -1);
	NEAR(Wpn_MaxSpeed(&p), 221, 0.01);
	/* switching to a weapon you don't have is refused; switching cancels reload and zoom */
	CHECK(Wpn_Select(&p, WPN_M4A1, 6.0f) == 0);
	Wpn_Select(&p, WPN_AWP, 7.0f);
	Wpn_Scope(&p, 8.0f);
	p.clip[WPN_AWP] = 1;
	CHECK(Wpn_Reload(&p, 9.0f) == 1);
	Wpn_Select(&p, WPN_AK47, 9.5f);
	CHECK(p.reloaddone == 0 && p.scoped == 0);
	CHECK(p.nextattack > 9.5f);                        /* draw delay */
}

static void test_damage(void)
{
	const wpn_def_t *ak = Wpn_Def(WPN_AK47), *awp = Wpn_Def(WPN_AWP);
	float hp, al;
	NEAR(Wpn_RawDamage(ak, HITGROUP_CHEST, 0, 1.0f), 36.0, 1e-3);
	NEAR(Wpn_RawDamage(ak, HITGROUP_HEAD, 0, 1.0f), 144.0, 1e-3);
	NEAR(Wpn_RawDamage(ak, HITGROUP_STOMACH, 0, 1.0f), 45.0, 1e-3);
	NEAR(Wpn_RawDamage(ak, HITGROUP_LEFTLEG, 0, 1.0f), 27.0, 1e-3);
	NEAR(Wpn_RawDamage(ak, HITGROUP_CHEST, 500, 1.0f), 36.0 * 0.98, 1e-3);
	NEAR(Wpn_RawDamage(ak, HITGROUP_CHEST, 0, 0.5f), 18.0, 1e-3);
	CHECK(Wpn_RawDamage(awp, HITGROUP_CHEST, 0, 1.0f) > 100.0f);
	/* range falloff is monotonic */
	CHECK(Wpn_RawDamage(Wpn_Def(WPN_USP), HITGROUP_CHEST, 1000, 1.0f) < Wpn_RawDamage(Wpn_Def(WPN_USP), HITGROUP_CHEST, 100, 1.0f));

	/* armor: AK chest, 100 armor: health takes ratio 0.775, armor takes the rest * 0.5 */
	Wpn_ArmorDamage(36.0f, ak->armorratio, 100.0f, 1, &hp, &al);
	NEAR(hp, 36.0 * 0.775, 1e-3);
	NEAR(al, (36.0 - 36.0 * 0.775) * 0.5, 1e-3);
	/* no protection: unchanged */
	Wpn_ArmorDamage(36.0f, ak->armorratio, 100.0f, 0, &hp, &al);
	NEAR(hp, 36.0, 1e-6); NEAR(al, 0, 1e-6);
	Wpn_ArmorDamage(36.0f, ak->armorratio, 0.0f, 1, &hp, &al);
	NEAR(hp, 36.0, 1e-6);
	/* low armor runs out */
	Wpn_ArmorDamage(36.0f, ak->armorratio, 2.0f, 1, &hp, &al);
	NEAR(al, 2.0, 1e-6);
	NEAR(hp, 36.0 - 4.0, 1e-6);
}

static void test_penetration(void)
{
	const wpn_def_t *awp = Wpn_Def(WPN_AWP), *usp = Wpn_Def(WPN_USP), *m3 = Wpn_Def(WPN_M3), *knife = Wpn_Def(WPN_KNIFE);
	CHECK(Wpn_Penetrate(m3, 1.0f, 1.0f, 1) == 0);
	CHECK(Wpn_Penetrate(knife, 1.0f, 1.0f, 1) == 0);
	CHECK(Wpn_Penetrate(awp, 1.0f, 10.0f, 0) > 0);
	CHECK(Wpn_Penetrate(awp, 1.0f, 10.0f, 0) < 1.0f);
	CHECK(Wpn_Penetrate(awp, 1.0f, 200.0f, 0) == 0);
	/* thicker -> less power left */
	CHECK(Wpn_Penetrate(awp, 1.0f, 4.0f, 1) > Wpn_Penetrate(awp, 1.0f, 12.0f, 1));
	/* a .45 stops in a wall the AWP goes through */
	CHECK(Wpn_Penetrate(usp, 1.0f, 12.0f, 0) == 0 && Wpn_Penetrate(awp, 1.0f, 12.0f, 0) > 0);
}

static void test_rng(void)
{
	unsigned int seed = 123;
	int i;
	for (i = 0; i < 100000; i++)
	{
		float r = Wpn_RandSigned(&seed);
		CHECK(r >= -1.0f && r < 1.0f);
	}
	seed = 0;
	CHECK(Wpn_RandSigned(&seed) != 0 || seed != 0);
}

static void fuzz(long steps)
{
	wpn_player_t p; wpn_input_t in; wpn_shot_t s;
	unsigned int seed = 99, r = 7;
	float now = 1.0f;
	long i;
	int ids[] = { WPN_KNIFE, WPN_USP, WPN_GLOCK18, WPN_DEAGLE, WPN_MP5N, WPN_AK47, WPN_M4A1, WPN_SCOUT, WPN_AWP, WPN_M3, 2, 99, -1 };
	Wpn_Reset(&p);
	for (i = 0; i < 13; i++) Wpn_Give(&p, ids[i]);
	for (i = 0; i < steps; i++)
	{
		int op, k;
		r = r * 1664525u + 1013904223u;
		op = (r >> 24) % 8;
		now += (float)((r >> 8) & 0xff) / 1000.0f;
		in = stand((r >> 5) & 1);
		in.onground = (r >> 6) & 1; in.ducking = (r >> 7) & 1; in.speed2d = (float)((r >> 12) & 0x1ff);
		switch (op)
		{
		case 0: Wpn_Select(&p, ids[(r >> 16) % 13], now); break;
		case 1: Wpn_Reload(&p, now); break;
		case 2: Wpn_Scope(&p, now); break;
		case 3: p.ammo[1 + (r >> 20) % 10] = (int)((r >> 10) & 0x3f); break;
		default: Wpn_PrimaryAttack(&p, &in, now, &seed, &s); break;
		}
		Wpn_Think(&p, now);
		for (k = 0; k < WPN_MAXID; k++)
		{
			const wpn_def_t *w = Wpn_Def(k);
			if (w) { CHECK(p.clip[k] >= 0 && p.clip[k] <= w->clipsize); }
		}
		for (k = 0; k < AMMO_MAXTYPES; k++) CHECK(p.ammo[k] >= 0);
		CHECK(isfinite(p.accuracy) && p.accuracy >= 0);
		CHECK(Wpn_MaxSpeed(&p) >= 0);
		if (fails) { printf("fuzz stopped at step %ld\n", i); return; }
	}
}

int main(int argc, char **argv)
{
	long steps = argc > 1 ? atol(argv[1]) : 300000;
	test_table();
	test_fire_rate_and_ammo();
	test_semiauto();
	test_reload_partial_ammo();
	test_spread_states();
	test_ak_spray_grows_then_caps();
	test_pistol_accuracy();
	test_shotgun_pellets();
	test_scope_and_speed();
	test_damage();
	test_penetration();
	test_rng();
	fuzz(steps);
	printf(fails ? "wpn_test: %d FAILED\n" : "wpn_test: all passed\n", fails);
	return fails ? 1 : 0;
}
