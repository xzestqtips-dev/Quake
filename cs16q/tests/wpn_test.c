/* wpn_test.c - CS 1.6 weapon logic checks + fuzz under ASAN/UBSan. Usage: wpn_test [fuzz_steps] */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "wpn_cs.h"
#include "material_cs.h"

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

static void test_shotgun_shell_reload(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 3;
	float st, ins, en, t;
	int i, inserts = 0;
	Wpn_ShellTimes(WPN_M3, &st, &ins, &en);
	CHECK(st > 0 && ins > 0 && en > 0);
	Wpn_ShellTimes(WPN_AK47, &st, &ins, &en);
	CHECK(st == 0 && ins == 0 && en == 0);
	CHECK(Wpn_IsShotgun(Wpn_Def(WPN_M3)) && Wpn_IsShotgun(Wpn_Def(WPN_XM1014)) && !Wpn_IsShotgun(Wpn_Def(WPN_AK47)));

	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_M3);
	p.clip[WPN_M3] = 5;                                   /* three shells missing */
	Wpn_ShellTimes(WPN_M3, &st, &ins, &en);
	CHECK(Wpn_Reload(&p, 10.0f) == 1);
	CHECK(p.shell == 1 && (p.events & WPN_EV_SHELL_START));
	CHECK(p.clip[WPN_M3] == 5);                           /* nothing loaded by the start animation */
	CHECK(Wpn_Reload(&p, 10.1f) == 0);                    /* already running */
	p.events = 0;
	Wpn_Think(&p, 10.0f + st - 0.01f);
	CHECK(p.shell == 1 && p.events == 0);
	CHECK(Wpn_PrimaryAttack(&p, &in, 10.0f + st - 0.01f, &seed, &s) == 0);   /* cannot shoot before the first shell */
	Wpn_Think(&p, 10.0f + st + 0.001f);
	CHECK(p.shell == 2 && p.clip[WPN_M3] == 6 && (p.events & WPN_EV_SHELL_INSERT));
	CHECK(p.reloaddone > 0);
	/* one shell per insert time */
	t = 10.0f + st;
	for (i = 0; i < 3; i++)
	{
		t += ins;
		p.events = 0;
		Wpn_Think(&p, t + 0.001f);
		if (p.events & WPN_EV_SHELL_INSERT) inserts++;
	}
	CHECK(inserts == 2);                                  /* shells 7 and 8; after the 8th the finish phase begins */
	CHECK(p.clip[WPN_M3] == 8 && p.ammo[AMMO_BUCKSHOT] == 32 - 3);
	CHECK(p.shell == 3 && (p.events & WPN_EV_SHELL_END));
	CHECK(Wpn_PrimaryAttack(&p, &in, t + 0.01f, &seed, &s) == 0);   /* the pump */
	Wpn_Think(&p, t + en + 0.01f);
	CHECK(p.shell == 0 && p.reloaddone == 0);
	p.firedown = 0;                                       /* trigger released */
	CHECK(Wpn_PrimaryAttack(&p, &in, t + en + 0.02f, &seed, &s) == 1);
	p.firedown = 0; p.nextattack = 0;
	CHECK(Wpn_Reload(&p, t + 10.0f) == 1);                /* 7/8 now: reloads again */
}

static void test_shotgun_interrupt_and_limits(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 3;
	float st, ins, en;
	Wpn_ShellTimes(WPN_XM1014, &st, &ins, &en);
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_XM1014);
	p.clip[WPN_XM1014] = 0;
	p.ammo[AMMO_BUCKSHOT] = 2;
	CHECK(Wpn_Reload(&p, 1.0f) == 1);
	Wpn_Think(&p, 1.0f + st + 0.001f);
	CHECK(p.clip[WPN_XM1014] == 1 && p.shell == 2);
	/* firing between shells ends the reload and keeps what was loaded */
	CHECK(Wpn_PrimaryAttack(&p, &in, 1.0f + st + 0.01f, &seed, &s) == 1);
	CHECK(s.count == 6);
	CHECK(p.shell == 0 && p.reloaddone == 0 && p.clip[WPN_XM1014] == 0 && p.ammo[AMMO_BUCKSHOT] == 1);
	/* only one reserve shell: one insert, then the pump */
	p.firedown = 0; p.nextattack = 0;
	CHECK(Wpn_Reload(&p, 5.0f) == 1);
	Wpn_Think(&p, 5.0f + st + 0.001f);
	Wpn_Think(&p, 5.0f + st + ins + 0.002f);
	CHECK(p.clip[WPN_XM1014] == 1 && p.ammo[AMMO_BUCKSHOT] == 0 && p.shell == 3);
	/* a weapon switch cancels the whole thing */
	p.shell = 2; p.reloaddone = 99;
	Wpn_Give(&p, WPN_KNIFE);
	CHECK(Wpn_Select(&p, WPN_KNIFE, 6.0f) == 1);
	CHECK(p.shell == 0 && p.reloaddone == 0 && p.events == 0);
	/* a late Wpn_Think after a long pause must not loop forever or overfill */
	Wpn_Select(&p, WPN_XM1014, 7.0f);
	p.clip[WPN_XM1014] = 0; p.ammo[AMMO_BUCKSHOT] = 32;
	p.nextattack = 0;
	CHECK(Wpn_Reload(&p, 8.0f) == 1);
	Wpn_Think(&p, 1000.0f);
	CHECK(p.clip[WPN_XM1014] == 7 && p.ammo[AMMO_BUCKSHOT] == 25 && p.shell == 0);
}

static void test_silencer(void)
{
	wpn_player_t p; wpn_input_t in = stand(1); wpn_shot_t s; unsigned int seed = 5;
	float t = 5.0f;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_USP); Wpn_Give(&p, WPN_M4A1);
	CHECK(!(p.mode[WPN_USP] & WPN_MODE_SILENCED));
	CHECK(p.mode[WPN_M4A1] & WPN_MODE_SILENCED);          /* the M4A1 starts silenced */
	CHECK(Wpn_Select(&p, WPN_M4A1, 0.5f) == 1);
	CHECK(Wpn_Select(&p, WPN_USP, 1.0f) == 1);
	CHECK(Wpn_Secondary(&p, 1.0f) == WPN_SEC_BUSY);       /* still drawing */
	CHECK(Wpn_PrimaryAttack(&p, &in, t, &seed, &s) == 1);
	NEAR(s.dmgscale, 1.0, 1e-6);
	p.firedown = 0;
	CHECK(Wpn_Secondary(&p, t + 0.1f) == WPN_SEC_BUSY);   /* fire delay */
	CHECK(Wpn_Secondary(&p, t + 1.0f) == WPN_SEC_SILENCER);
	CHECK((p.mode[WPN_USP] & WPN_MODE_SILENCED) && (p.events & WPN_EV_ATTACH) && !(p.events & WPN_EV_DETACH));
	CHECK(Wpn_PrimaryAttack(&p, &in, t + 2.0f, &seed, &s) == 0);   /* busy with the animation */
	p.firedown = 0;
	CHECK(Wpn_PrimaryAttack(&p, &in, t + 5.0f, &seed, &s) == 1);
	NEAR(s.dmgscale, 30.0 / 34.0, 1e-5);
	p.events = 0; p.firedown = 0;
	CHECK(Wpn_Secondary(&p, t + 10.0f) == WPN_SEC_SILENCER);
	CHECK(!(p.mode[WPN_USP] & WPN_MODE_SILENCED) && (p.events & WPN_EV_DETACH));
	p.clip[WPN_USP] = 3;
	CHECK(Wpn_Reload(&p, t + 20.0f) == 1);
	CHECK(Wpn_Secondary(&p, t + 20.1f) == WPN_SEC_BUSY);  /* not while reloading */
	/* M4A1: same toggle, no damage change; weapons without secondary say so */
	Wpn_Select(&p, WPN_M4A1, t + 30.0f);
	CHECK(Wpn_Secondary(&p, t + 40.0f) == WPN_SEC_SILENCER);
	CHECK(!(p.mode[WPN_M4A1] & WPN_MODE_SILENCED));
	CHECK(Wpn_PrimaryAttack(&p, &in, t + 50.0f, &seed, &s) == 1);
	NEAR(s.dmgscale, 1.0, 1e-6);
	Wpn_Give(&p, WPN_AK47);
	Wpn_Select(&p, WPN_AK47, t + 60.0f);
	CHECK(Wpn_Secondary(&p, t + 70.0f) == WPN_SEC_NONE);
	Wpn_Give(&p, WPN_AWP);
	Wpn_Select(&p, WPN_AWP, t + 80.0f);
	CHECK(Wpn_Secondary(&p, t + 90.0f) == WPN_SEC_SCOPE && p.scoped == 1);
}

static void test_burst(void)
{
	wpn_player_t p; wpn_input_t in = stand(1), off = stand(0); wpn_shot_t s; unsigned int seed = 9;
	float t = 5.0f, tt;
	int shots = 0, i;
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_GLOCK18);
	Wpn_Select(&p, WPN_GLOCK18, 0.0f);
	CHECK(Wpn_Secondary(&p, t) == WPN_SEC_BURST && (p.mode[WPN_GLOCK18] & WPN_MODE_BURST));
	/* one trigger pull = three shots with the gap, then the cooldown */
	CHECK(Wpn_PrimaryAttack(&p, &in, t + 1.0f, &seed, &s) == 1);
	CHECK(p.burstleft == 2 && p.clip[WPN_GLOCK18] == 19);
	shots = 1;
	CHECK(Wpn_BurstShot(&p, &in, t + 1.0f + 0.01f, &seed, &s) == 0);   /* too early */
	CHECK(Wpn_PrimaryAttack(&p, &in, t + 1.0f + 0.06f, &seed, &s) == 0);   /* no manual shot in a burst */
	for (tt = t + 1.0f, i = 0; i < 40 && p.burstleft > 0; i++)
	{
		tt += 0.02f;
		if (Wpn_BurstShot(&p, &in, tt, &seed, &s)) { shots++; CHECK(s.count == 1); }
	}
	CHECK(shots == 3 && p.burstleft == 0 && p.clip[WPN_GLOCK18] == 17);
	CHECK(Wpn_PrimaryAttack(&p, &in, tt + 0.1f, &seed, &s) == 0);      /* cooldown */
	CHECK(Wpn_PrimaryAttack(&p, &off, tt + 0.2f, &seed, &s) == 0);
	CHECK(Wpn_PrimaryAttack(&p, &in, tt + 1.0f, &seed, &s) == 1);      /* released and pressed again */
	/* the burst stops when the magazine runs dry or a reload starts */
	p.burstleft = 2; p.burstnext = 0; p.clip[WPN_GLOCK18] = 0;
	CHECK(Wpn_BurstShot(&p, &in, 100.0f, &seed, &s) == 0 && p.burstleft == 0);
	p.burstleft = 2; p.burstnext = 0; p.clip[WPN_GLOCK18] = 5; p.nextattack = 0;
	CHECK(Wpn_Reload(&p, 100.0f) == 1 && p.burstleft == 0);
	/* toggling is refused mid-burst, and works back */
	p.reloaddone = 0; p.burstleft = 1;
	CHECK(Wpn_Secondary(&p, 200.0f) == WPN_SEC_BUSY);
	p.burstleft = 0;
	CHECK(Wpn_Secondary(&p, 200.0f) == WPN_SEC_BURST && !(p.mode[WPN_GLOCK18] & WPN_MODE_BURST));
	/* FAMAS has it too, and stays automatic in its normal mode */
	Wpn_Give(&p, WPN_FAMAS);
	Wpn_Select(&p, WPN_FAMAS, 300.0f);
	in = stand(1);
	CHECK(Wpn_PrimaryAttack(&p, &in, 310.0f, &seed, &s) == 1);
	CHECK(Wpn_PrimaryAttack(&p, &in, 310.0f + Wpn_Def(WPN_FAMAS)->firedelay + 0.001f, &seed, &s) == 1);
	p.nextattack = 0; p.firedown = 0;
	CHECK(Wpn_Secondary(&p, 320.0f) == WPN_SEC_BURST);
	CHECK(Wpn_PrimaryAttack(&p, &in, 330.0f, &seed, &s) == 1 && p.burstleft == 2);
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
	int ids[] = { WPN_KNIFE, WPN_USP, WPN_GLOCK18, WPN_DEAGLE, WPN_MP5N, WPN_AK47, WPN_M4A1, WPN_SCOUT, WPN_AWP, WPN_M3, 2, 99, -1, WPN_XM1014, WPN_FAMAS };
	Wpn_Reset(&p);
	for (i = 0; i < 15; i++) Wpn_Give(&p, ids[i]);
	for (i = 0; i < steps; i++)
	{
		int op, k;
		r = r * 1664525u + 1013904223u;
		op = (r >> 24) % 10;
		now += (float)((r >> 8) & 0xff) / 1000.0f;
		in = stand((r >> 5) & 1);
		in.onground = (r >> 6) & 1; in.ducking = (r >> 7) & 1; in.speed2d = (float)((r >> 12) & 0x1ff);
		switch (op)
		{
		case 0: Wpn_Select(&p, ids[(r >> 16) % 15], now); break;
		case 1: Wpn_Reload(&p, now); break;
		case 2: Wpn_Scope(&p, now); break;
		case 3: p.ammo[1 + (r >> 20) % 10] = (int)((r >> 10) & 0x3f); break;
		case 4: Wpn_Secondary(&p, now); break;
		case 5: Wpn_BurstShot(&p, &in, now, &seed, &s); break;
		default: Wpn_PrimaryAttack(&p, &in, now, &seed, &s); break;
		}
		Wpn_Think(&p, now);
		p.events &= (unsigned)(r >> 3);      /* the game clears what it handled, sometimes all of it */
		for (k = 0; k < WPN_MAXID; k++)
		{
			const wpn_def_t *w = Wpn_Def(k);
			if (w) { CHECK(p.clip[k] >= 0 && p.clip[k] <= w->clipsize); }
		}
		for (k = 0; k < AMMO_MAXTYPES; k++) CHECK(p.ammo[k] >= 0);
		CHECK(isfinite(p.accuracy) && p.accuracy >= 0);
		CHECK(Wpn_MaxSpeed(&p) >= 0);
		CHECK(p.shell >= 0 && p.shell <= 3 && (p.shell == 0 || p.reloaddone > 0));
		CHECK(p.burstleft >= 0 && p.burstleft <= 2);
		CHECK((p.events & ~31u) == 0);
		if (fails) { printf("fuzz stopped at step %ld\n", i); return; }
	}
}

static void test_drop_pickup(void)
{
	wpn_player_t p, q;
	int clip, ammo;

	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_KNIFE);
	Wpn_Give(&p, WPN_USP);
	Wpn_Give(&p, WPN_AK47);
	Wpn_Select(&p, WPN_AK47, 0.0f);
	p.clip[WPN_AK47] = 12;
	CHECK(Wpn_Slot(WPN_AK47) == 1 && Wpn_Slot(WPN_USP) == 2 && Wpn_Slot(WPN_KNIFE) == 3);
	CHECK(Wpn_Drop(&p, WPN_KNIFE, 1.0f, &clip, &ammo) == 0);        /* knife is not droppable */
	CHECK(Wpn_Drop(&p, WPN_AWP, 1.0f, &clip, &ammo) == 0);          /* not carried */
	CHECK(Wpn_Drop(&p, WPN_AK47, 1.0f, &clip, &ammo) == 1);
	CHECK(clip == 12 && ammo == 90 && p.ammo[AMMO_762NATO] == 0);
	CHECK(!p.has[WPN_AK47] && p.weapon == WPN_USP);                 /* falls back to the pistol */
	CHECK(p.nextattack > 1.0f);                                     /* draw delay */
	CHECK(Wpn_Drop(&p, WPN_USP, 2.0f, &clip, &ammo) == 1 && p.weapon == WPN_KNIFE);

	Wpn_Reset(&q);
	Wpn_Give(&q, WPN_KNIFE);
	Wpn_Give(&q, WPN_USP);
	CHECK(Wpn_Pickup(&q, WPN_USP, 5, 10) == 0);                      /* slot taken */
	CHECK(Wpn_Pickup(&q, WPN_AK47, 12, 90) == 1);
	CHECK(q.has[WPN_AK47] && q.clip[WPN_AK47] == 12 && q.ammo[AMMO_762NATO] == 90);
	CHECK(Wpn_Pickup(&q, WPN_M4A1, 30, 90) == 0);                    /* second primary refused */
	CHECK(Wpn_Pickup(&q, 2, 1, 1) == 0);                             /* unknown id */

	/* drop during a shell reload and with a silencer: no stale state */
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_M3);
	p.shell = 2; p.shellnext = 5.0f;
	CHECK(Wpn_Drop(&p, WPN_M3, 1.0f, &clip, &ammo) == 1 && p.shell == 0 && p.shellnext == 0);
	Wpn_Give(&p, WPN_USP);
	p.mode[WPN_USP] = WPN_MODE_SILENCED;
	CHECK(Wpn_Drop(&p, WPN_USP, 1.0f, &clip, &ammo) == 1 && p.mode[WPN_USP] == 0);

	/* shared ammo type stays with the player */
	Wpn_Reset(&p);
	Wpn_Give(&p, WPN_USP);
	Wpn_Give(&p, WPN_UMP45);
	CHECK(Wpn_Drop(&p, WPN_UMP45, 1.0f, &clip, &ammo) == 1 && ammo == 0 && p.ammo[AMMO_45ACP] > 0);

	/* clip and reserve are clamped */
	Wpn_Reset(&q);
	CHECK(Wpn_Pickup(&q, WPN_AK47, 999, 9999) == 1);
	CHECK(q.clip[WPN_AK47] == Wpn_Def(WPN_AK47)->clipsize && q.ammo[AMMO_762NATO] == Wpn_Def(WPN_AK47)->maxammo);
	CHECK(q.weapon == WPN_AK47);                                     /* nothing was held, so it is selected */
}

static void test_materials(void)
{
	const wpn_def_t *ak = Wpn_Def(WPN_AK47), *awp = Wpn_Def(WPN_AWP), *usp = Wpn_Def(WPN_USP), *m3 = Wpn_Def(WPN_M3);
	float ps, dm;

	Mat_Clear();
	CHECK(Mat_Find("metal2") == MAT_METAL && Mat_Find("plain") == MAT_CONCRETE);      /* keyword fallback */
	CHECK(Mat_Load("// c\nM  METAL1_1\r\nw crate01\n  T\tTILE_X\nbad\nQ\n9 NUM\n") == 3);
	CHECK(Mat_Count() == 3);
	CHECK(Mat_Find("METAL1_1") == MAT_METAL && Mat_Find("metal1_1") == MAT_METAL);
	CHECK(Mat_Find("+0metal1_1") == MAT_METAL && Mat_Find("{crate01") == MAT_WOOD && Mat_Find("-1TILE_X") == MAT_TILE);
	CHECK(Mat_Find("metal_other") == MAT_CONCRETE);                                   /* file loaded: unlisted = concrete */
	CHECK(Mat_Find(NULL) == MAT_CONCRETE && Mat_Find("") == MAT_CONCRETE);
	Mat_Load("D METAL1_1\n");
	CHECK(Mat_Find("metal1_1") == MAT_DIRT);                                          /* later line wins */
	Mat_Clear();

	Mat_Params(MAT_WOOD, &ps, &dm);
	NEAR(ps, 1.0f, 1e-6); NEAR(dm, 0.6f, 1e-6);
	Mat_Params(MAT_METAL, &ps, &dm);
	NEAR(ps, 0.15f, 1e-6); NEAR(dm, 0.2f, 1e-6);
	Mat_Params(0, &ps, &dm);
	NEAR(ps, 1.0f, 1e-6); NEAR(dm, 0.5f, 1e-6);                                       /* unknown material: stock default */

	/* thickness limit = ammo power * material scale; AK 7.62 power 39 */
	Mat_Params(MAT_WOOD, &ps, &dm);
	CHECK(Wpn_PenetrateMat(ak, 1.0f, 30.0f, ps, dm) > 0);
	CHECK(Wpn_PenetrateMat(ak, 1.0f, 40.0f, ps, dm) == 0);
	Mat_Params(MAT_METAL, &ps, &dm);
	CHECK(Wpn_PenetrateMat(ak, 1.0f, 5.0f, ps, dm) > 0);
	CHECK(Wpn_PenetrateMat(ak, 1.0f, 7.0f, ps, dm) == 0);                             /* 39 * 0.15 = 5.85 */
	CHECK(Wpn_PenetrateMat(awp, 1.0f, 6.5f, ps, dm) > 0);                             /* 45 * 0.15 = 6.75 */
	Mat_Params(MAT_CONCRETE, &ps, &dm);
	CHECK(Wpn_PenetrateMat(usp, 1.0f, 5.0f, ps, dm) == 0);                            /* .45 ACP: 15 * 0.25 */
	CHECK(Wpn_PenetrateMat(m3, 1.0f, 1.0f, ps, dm) == 0);                             /* shotgun never */
	NEAR(Wpn_PenetrateMat(awp, 0.8f, 5.0f, ps, dm), 0.4f, 1e-5);                       /* power carries and halves */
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
	test_shotgun_shell_reload();
	test_shotgun_interrupt_and_limits();
	test_silencer();
	test_burst();
	test_damage();
	test_penetration();
	test_rng();
	test_drop_pickup();
	test_materials();
	fuzz(steps);
	printf(fails ? "wpn_test: %d FAILED\n" : "wpn_test: all passed\n", fails);
	return fails ? 1 : 0;
}
