/*
 * pm_test.c - checks the CS 1.6 movement port (engine/pm_cs.c) against a fake world:
 *   floor at z = 0 (solid below), optional wall at x = 500 (solid beyond).
 * Numbers asserted are the stock CS 1.6 / GoldSrc values: 800 gravity, 45 unit jump, 320 maxspeed, 1.2x bunnyhop cap.
 * Also a random-input fuzz (run under ASAN/UBSan in CI): no NaN, no runaway velocity, never stuck in the floor.
 *   gcc -std=gnu89 -fsanitize=address,undefined -Icsq/engine pm_test.c ../engine/pm_cs.c -lm
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "pm_cs.h"

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int   have_wall;
static float client_cap = -1;   /* playermove_t.clientmaxspeed; < 0 = same as sv_maxspeed */
static float wall_x = 500;

typedef struct { float n[3]; float d; } plane_t;

static int pt_solid(const float *p)
{
	if (p[2] < 0) return 1;
	if (have_wall && p[0] > wall_x) return 1;
	return 0;
}

/* swept box vs. half-spaces (solid where n.x < d) */
static pmtrace_t trace_box(const float *mins, const float *maxs, const float *start, const float *end)
{
	plane_t pl[2]; int np = 0, i, k;
	pmtrace_t t;
	float best = 1.0f;

	memset(&t, 0, sizeof(t));
	t.fraction = 1; t.ent = -1;
	t.endpos[0] = end[0]; t.endpos[1] = end[1]; t.endpos[2] = end[2];

	pl[np].n[0] = 0; pl[np].n[1] = 0; pl[np].n[2] = 1; pl[np].d = 0; np++;
	if (have_wall) { pl[np].n[0] = -1; pl[np].n[1] = 0; pl[np].n[2] = 0; pl[np].d = -wall_x; np++; }

	for (k = 0; k < np; k++)
	{
		float ds = 0, de = 0, ofs = 0;
		for (i = 0; i < 3; i++)
			ofs += pl[k].n[i] * (pl[k].n[i] > 0 ? mins[i] : maxs[i]);
		for (i = 0; i < 3; i++) { ds += pl[k].n[i] * start[i]; de += pl[k].n[i] * end[i]; }
		ds += ofs - pl[k].d; de += ofs - pl[k].d;
		if (ds < 0) { t.startsolid = 1; if (de < 0) t.allsolid = 1; if (t.ent < 0) t.ent = 0; continue; }
		if (de < 0)
		{
			float f = (ds - 0.03125f) / (ds - de);
			if (f < 0) f = 0;
			if (f < best) { best = f; memcpy(t.plane.normal, pl[k].n, sizeof(t.plane.normal)); t.plane.dist = pl[k].d; t.ent = 0; }
		}
	}
	if (best < 1.0f)
	{
		t.fraction = best;
		for (i = 0; i < 3; i++) t.endpos[i] = start[i] + best * (end[i] - start[i]);
	}
	if (t.allsolid) t.fraction = 0;
	return t;
}

static playermove_t *g;
static pmtrace_t cb_trace(float *s, float *e, int fl, int ig) { return trace_box(g->player_mins[g->usehull], g->player_maxs[g->usehull], s, e); }
static int cb_test(float *p, pmtrace_t *tr)
{
	pmtrace_t t = trace_box(g->player_mins[g->usehull], g->player_maxs[g->usehull], p, p);
	if (tr) *tr = t;
	return t.startsolid ? 0 : -1;
}
static int cb_contents(float *p, int *tc) { int c = pt_solid(p) ? -2 : -1; if (tc) *tc = c; return c; }
static int cb_true(float *p) { return pt_solid(p) ? -2 : -1; }
static void cb_stuck(int e, pmtrace_t *t) {}
static int cb_rand(int lo, int hi) { return hi <= lo ? lo : lo + rand() % (hi - lo + 1); }
static void cb_print(char *f, ...) {}

static playermove_t pm;
static movevars_t mv;

static void setup(void)
{
	memset(&pm, 0, sizeof(pm));
	PM_SetDefaultHulls(&pm);
	PM_SetDefaultMovevars(&mv);
	pm.movevars = &mv;
	pm.Con_DPrintf = cb_print; pm.Con_Printf = cb_print;
	pm.PM_PlayerTrace = cb_trace; pm.PM_TestPlayerPosition = cb_test;
	pm.PM_PointContents = cb_contents; pm.PM_TruePointContents = cb_true;
	pm.PM_StuckTouch = cb_stuck; pm.RandomLong = cb_rand;
	pm.multiplayer = 1; pm.server = 1;
	pm.gravity = 1; pm.friction = 1;
	pm.movetype = 3;
	pm.maxspeed = pm.clientmaxspeed = mv.maxspeed;
	pm.view_ofs[2] = PM_VEC_VIEW;
	pm.numphysent = 1;
	pm.onground = -1;
	pm.frametime = 0.01f; pm.cmd.msec = 10;
	pm.origin[2] = 36.0f;            /* standing, feet on the floor */
	g = &pm;
	have_wall = 0;
	client_cap = -1;
	PM_Init(&pm);
}

static void step(float fwd, float side, int buttons)
{
	pm.cmd.forwardmove = fwd; pm.cmd.sidemove = side; pm.cmd.buttons = buttons;
	pm.cmd.msec = (int)(pm.frametime * 1000.0f + 0.5f);
	pm.maxspeed = mv.maxspeed;
	pm.clientmaxspeed = client_cap >= 0 ? client_cap : mv.maxspeed;
	pm.numtouch = 0; pm.nummoveent = 0;
	PM_Move(&pm, 1);
	pm.oldbuttons = buttons;
	pm.time += pm.frametime;
}

static float hspeed(void) { return (float)sqrt(pm.velocity[0]*pm.velocity[0] + pm.velocity[1]*pm.velocity[1]); }

static void settle(void) { int i; for (i = 0; i < 50; i++) step(0, 0, 0); }

int main(void)
{
	int i, maxj;
	float top, prev;

	/* ---- standing still ---- */
	setup(); settle();
	CHECK(pm.onground != -1, "should be on ground after settling");
	CHECK(fabs(pm.origin[2] - 36.0f) < 0.1f, "z = %f, expected 36", pm.origin[2]);
	CHECK(hspeed() < 0.01f && fabs(pm.velocity[2]) < 0.01f, "velocity not zero at rest");

	/* ---- walking: converges to maxspeed (320) ---- */
	setup(); settle();
	for (i = 0; i < 300; i++) step(400, 0, 0);
	CHECK(hspeed() > 318.0f && hspeed() <= 320.5f, "walk speed %f, expected ~320", hspeed());
	CHECK(pm.onground != -1, "should stay on ground while walking");

	/* diagonal movement must not be faster than straight */
	setup(); settle();
	for (i = 0; i < 300; i++) step(400, 400, 0);
	CHECK(hspeed() <= 320.5f, "diagonal speed %f exceeds maxspeed", hspeed());

	/* ---- friction: coasting to a stop ---- */
	setup(); settle();
	pm.velocity[0] = 300;
	prev = 300;
	for (i = 0; i < 400; i++)
	{
		step(0, 0, 0);
		CHECK(hspeed() <= prev + 0.001f, "friction must not add speed");
		prev = hspeed();
	}
	CHECK(hspeed() < 0.5f, "did not stop, speed %f", hspeed());

	/* ---- gravity: 1 s of free fall ---- */
	setup(); pm.origin[2] = 5000; pm.frametime = 0.01f;
	for (i = 0; i < 100; i++) step(0, 0, 0);
	CHECK(fabs(pm.velocity[2] + 800.0f) < 12.0f, "fall velocity after 1s = %f, expected ~-800", pm.velocity[2]);
	CHECK(pm.onground == -1, "must be airborne");

	/* ---- jump: v0 = sqrt(2*800*45) = 268.3, apex ~ 45 units ---- */
	setup(); settle();
	step(0, 0, PM_IN_JUMP);
	CHECK(fabs(pm.velocity[2] - 268.3f) < 8.0f, "jump velocity %f, expected ~268", pm.velocity[2]);
	top = pm.origin[2];
	for (i = 0; i < 100; i++) { step(0, 0, 0); if (pm.origin[2] > top) top = pm.origin[2]; }
	CHECK(fabs((top - 36.0f) - 45.0f) < 3.0f, "jump height %f, expected ~45", top - 36.0f);
	CHECK(pm.onground != -1, "must land again");

	/* holding jump does not auto-bunnyhop (needs a fresh press) */
	setup(); settle();
	maxj = 0;
	step(0, 0, PM_IN_JUMP);
	prev = pm.velocity[2];
	for (i = 0; i < 400; i++) { step(0, 0, PM_IN_JUMP); if (pm.velocity[2] > 200.0f && prev < 100.0f) maxj++; prev = pm.velocity[2]; }
	CHECK(maxj == 0, "held jump re-jumped %d times", maxj);

	/* ---- bunnyhop speed cap: 1.2 * maxspeed = 384 ---- */
	setup(); settle();
	pm.velocity[0] = 800;
	step(0, 0, PM_IN_JUMP);
	CHECK(hspeed() <= 320.0f * 1.2f + 1.0f, "bunnyhop speed %f not capped", hspeed());

	/* ---- air control: air accelerate lets you steer but is capped at 30 wishspeed ---- */
	setup(); pm.origin[2] = 2000; pm.velocity[0] = 250;
	for (i = 0; i < 50; i++) step(0, 400, 0);
	CHECK(fabs(pm.velocity[1]) > 5.0f && fabs(pm.velocity[1]) <= 31.0f, "air strafing vy = %f, expected 0 < |vy| <= 30", pm.velocity[1]);

	/* ---- duck ---- */
	setup(); settle();
	for (i = 0; i < 60; i++) step(0, 0, PM_IN_DUCK);
	CHECK(pm.flags & PM_FL_DUCKING, "should be ducking");
	CHECK(pm.usehull == PM_HULL_DUCK, "duck hull not selected");
	CHECK(fabs(pm.view_ofs[2] - PM_VEC_DUCK_VIEW) < 0.5f, "duck view %f, expected 12", pm.view_ofs[2]);
	CHECK(pm.onground != -1 && fabs(pm.origin[2] - 18.0f) < 0.1f, "ducked feet must stay on the floor (z %f)", pm.origin[2]);
	for (i = 0; i < 60; i++) step(0, 0, 0);
	CHECK(!(pm.flags & PM_FL_DUCKING), "should have un-ducked");
	CHECK(fabs(pm.origin[2] - 36.0f) < 0.1f && fabs(pm.view_ofs[2] - PM_VEC_VIEW) < 0.5f, "stand again z=%f view=%f", pm.origin[2], pm.view_ofs[2]);

	/* ducking slows you down to ~1/3 */
	setup(); settle();
	for (i = 0; i < 60; i++) step(0, 0, PM_IN_DUCK);
	for (i = 0; i < 300; i++) step(400, 0, PM_IN_DUCK);
	CHECK(hspeed() < 320.0f * 0.4f, "ducked walk speed %f too fast", hspeed());

	/* ---- per-weapon max speed: clientmaxspeed is the weapon limit, the smaller of it and sv_maxspeed wins ---- */
	CHECK(PM_CSWeaponMaxSpeed(PM_CSW_KNIFE, 0, 0) == 250.0f, "knife speed");
	CHECK(PM_CSWeaponMaxSpeed(PM_CSW_KNIFE, 0, 1) == 180.0f, "knife with shield");
	CHECK(PM_CSWeaponMaxSpeed(PM_CSW_AK47, 0, 0) == 221.0f, "ak47 speed");
	CHECK(PM_CSWeaponMaxSpeed(PM_CSW_AWP, 0, 0) == 210.0f && PM_CSWeaponMaxSpeed(PM_CSW_AWP, 1, 0) == 150.0f, "awp speeds");
	CHECK(PM_CSWeaponMaxSpeed(PM_CSW_SCOUT, 0, 0) == 260.0f && PM_CSWeaponMaxSpeed(PM_CSW_SCOUT, 1, 0) == 220.0f, "scout speeds");
	CHECK(PM_CSWeaponMaxSpeed(PM_CSW_SG552, 1, 0) == 200.0f && PM_CSWeaponMaxSpeed(PM_CSW_P90, 0, 0) == 245.0f, "sg552 / p90");
	CHECK(PM_CSWeaponMaxSpeed(PM_CSW_NONE, 0, 0) == 0.0f && PM_CSWeaponMaxSpeed(99, 0, 0) == 0.0f && PM_CSWeaponMaxSpeed(-1, 0, 0) == 0.0f, "unknown weapon must give 0");
	for (i = 1; i < PM_CSW_COUNT; i++)
		CHECK(PM_CSWeaponMaxSpeed(i, 0, 0) >= 210.0f && PM_CSWeaponMaxSpeed(i, 0, 0) <= 260.0f, "weapon %d speed %f out of CS range", i, PM_CSWeaponMaxSpeed(i, 0, 0));

	setup(); settle(); client_cap = 221;
	for (i = 0; i < 300; i++) step(400, 0, 0);
	CHECK(hspeed() > 219.0f && hspeed() <= 221.5f, "ak47 walk speed %f, expected ~221", hspeed());
	setup(); settle(); client_cap = 150;
	for (i = 0; i < 300; i++) step(400, 400, 0);
	CHECK(hspeed() <= 150.5f, "scoped diagonal speed %f exceeds 150", hspeed());
	setup(); settle(); client_cap = 0;          /* 0 = no weapon limit, sv_maxspeed applies */
	for (i = 0; i < 300; i++) step(400, 0, 0);
	CHECK(hspeed() > 318.0f && hspeed() <= 320.5f, "unlimited weapon speed %f, expected ~320", hspeed());
	setup(); settle(); client_cap = 500;        /* a weapon limit above sv_maxspeed cannot raise it */
	for (i = 0; i < 300; i++) step(400, 0, 0);
	CHECK(hspeed() <= 320.5f, "weapon cap 500 raised speed to %f", hspeed());
	setup(); settle(); client_cap = 250;        /* bunnyhop cap follows the limited speed (1.2 x 250) */
	pm.velocity[0] = 800;
	step(0, 0, PM_IN_JUMP);
	CHECK(hspeed() <= 250.0f * 1.2f + 1.0f, "bunnyhop speed %f with a 250 weapon", hspeed());

	/* ---- wall: slide along it, never go through ---- */
	setup(); have_wall = 1; settle();
	pm.velocity[0] = 300;
	for (i = 0; i < 200; i++) step(400, 100, 0);
	CHECK(pm.origin[0] + 16.0f <= wall_x + 0.5f, "went into the wall: x=%f", pm.origin[0]);

	/* ---- fuzz ---- */
	for (i = 0; i < 300000; i++)
	{
		int b = 0, r = rand();
		if (i % 5000 == 0) { setup(); have_wall = r & 1; pm.origin[0] = (float)(rand() % 400); pm.origin[2] = (float)(36 + rand() % 200); }
		if (r & 2) b |= PM_IN_JUMP;
		if (r & 4) b |= PM_IN_DUCK;
		pm.frametime = 0.001f + (float)(rand() % 40) / 1000.0f;
		step((float)(rand() % 801 - 400), (float)(rand() % 801 - 400), b);
		if (!(pm.origin[0] == pm.origin[0]) || !(pm.origin[2] == pm.origin[2]) || !(pm.velocity[0] == pm.velocity[0]))
		{ CHECK(0, "NaN at iteration %d", i); break; }
		if (fabs(pm.velocity[0]) > 2001 || fabs(pm.velocity[1]) > 2001 || fabs(pm.velocity[2]) > 2001)
		{ CHECK(0, "velocity runaway at iteration %d: %f %f %f", i, pm.velocity[0], pm.velocity[1], pm.velocity[2]); break; }
		if (pm.origin[2] + pm.player_mins[pm.usehull][2] < -0.1f)
		{ CHECK(0, "fell through the floor at iteration %d: z=%f", i, pm.origin[2]); break; }
		if (have_wall && pm.origin[0] + 16.0f > wall_x + 0.5f)
		{ CHECK(0, "wall penetration at iteration %d: x=%f", i, pm.origin[0]); break; }
	}

	printf("pm_test: %d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
