/*
 * hull_test.c - runs the real WinQuake/world.c (SV_Move / SV_ClipMoveToEntity) against a fake BSP world and checks
 * the tall-box handling that gives the CS 1.6 standing player (32x32x72) a real 72 unit world hull on Quake maps.
 *
 * Fake world: floor (solid z < 0), ceiling (solid z > CEIL), wall (solid x > WALL).  Only hull 1 exists, built as
 * Quake's compiler would: the world expanded by the 32x32x56 box (-16,-16,-24)..(16,16,32).
 *   gcc -std=gnu89 -fsanitize=address,undefined -IWinQuake -Ics16q/engine cs16q/tests/hull_test.c \
 *       WinQuake/world.c WinQuake/mathlib.c -lm
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "quakedef.h"

#define CEIL 100.0f
#define WALL 200.0f

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- symbols world.c wants from the rest of the engine ---- */
server_t sv;
globalvars_t *pr_global_struct;
void Sys_Error (char *error, ...) { printf("Sys_Error: %s\n", error); exit(2); }
void Con_DPrintf (char *fmt, ...) { }
void PR_ExecuteProgram (func_t fnum) { }
/* common.c's link list helpers */
void ClearLink (link_t *l) { l->prev = l->next = l; }
void RemoveLink (link_t *l) { l->next->prev = l->prev; l->prev->next = l->next; }
void InsertLinkBefore (link_t *l, link_t *before) { l->next = before; l->prev = before->prev; l->prev->next = l; l->next->prev = l; }

static dclipnode_t nodes[3];
static mplane_t  planes[3];
static model_t  worldmodel;
static edict_t  *world;

static void setup_world (void)
{
	int i;

	/* node 0: z = 24 (hull origin of a standing 56 box resting on the floor); below it is solid */
	planes[0].type = 2; planes[0].normal[2] = 1; planes[0].dist = 24;
	nodes[0].planenum = 0; nodes[0].children[0] = 1; nodes[0].children[1] = CONTENTS_SOLID;
	/* node 1: z = CEIL - 32 (box top touches the ceiling); above it is solid */
	planes[1].type = 2; planes[1].normal[2] = 1; planes[1].dist = CEIL - 32;
	nodes[1].planenum = 1; nodes[1].children[0] = CONTENTS_SOLID; nodes[1].children[1] = 2;
	/* node 2: x = WALL - 16; beyond it is solid */
	planes[2].type = 0; planes[2].normal[0] = 1; planes[2].dist = WALL - 16;
	nodes[2].planenum = 2; nodes[2].children[0] = CONTENTS_SOLID; nodes[2].children[1] = CONTENTS_EMPTY;

	memset (&worldmodel, 0, sizeof(worldmodel));
	worldmodel.type = mod_brush;
	for (i = 0; i < 4; i++)
	{
		worldmodel.hulls[i].clipnodes = nodes;
		worldmodel.hulls[i].planes = planes;
		worldmodel.hulls[i].firstclipnode = 0;
		worldmodel.hulls[i].lastclipnode = 2;
	}
	worldmodel.hulls[1].clip_mins[0] = -16; worldmodel.hulls[1].clip_mins[1] = -16; worldmodel.hulls[1].clip_mins[2] = -24;
	worldmodel.hulls[1].clip_maxs[0] = 16;  worldmodel.hulls[1].clip_maxs[1] = 16;  worldmodel.hulls[1].clip_maxs[2] = 32;
	for (i = 0; i < 3; i++) { worldmodel.mins[i] = -4096; worldmodel.maxs[i] = 4096; }

	world = calloc (1, sizeof(edict_t));
	world->v.solid = SOLID_BSP;
	world->v.movetype = MOVETYPE_PUSH;
	world->v.modelindex = 1;
	sv.edicts = world;
	sv.num_edicts = 1;
	sv.worldmodel = &worldmodel;
	sv.models[1] = &worldmodel;
	SV_ClearWorld ();
}

static trace_t go (float zmin, float zmax, float sx, float sy, float sz, float ex, float ey, float ez)
{
	vec3_t mins, maxs, s, e;
	mins[0] = -16; mins[1] = -16; mins[2] = zmin;
	maxs[0] = 16;  maxs[1] = 16;  maxs[2] = zmax;
	s[0] = sx; s[1] = sy; s[2] = sz;
	e[0] = ex; e[1] = ey; e[2] = ez;
	return SV_Move (s, mins, maxs, e, MOVE_NOMONSTERS, NULL);
}

static int near (float a, float b) { return fabs(a - b) < 0.1f; }

int main (void)
{
	trace_t t;
	float z;

	setup_world ();

	/* ---- unchanged: Quake's own 56 unit player hull ---- */
	t = go (-24, 32, 0, 0, 80, 0, 0, -100);
	CHECK(near(t.endpos[2], 24) && t.fraction < 1 && t.ent == world, "56 box lands at z=%f, expected 24", t.endpos[2]);
	t = go (-24, 32, 0, 0, 50, 0, 0, 200);
	CHECK(near(t.endpos[2], CEIL - 32), "56 box hits the ceiling at z=%f, expected %f", t.endpos[2], CEIL - 32);

	/* ---- CS standing player, 72 tall, origin in the middle: feet at -36, head at +36 ---- */
	t = go (-36, 36, 0, 0, 80, 0, 0, -100);
	CHECK(near(t.endpos[2], 36) && t.ent == world, "72 box lands at z=%f, expected 36 (feet on the floor)", t.endpos[2]);
	t = go (-36, 36, 0, 0, 50, 0, 0, 200);
	CHECK(near(t.endpos[2], CEIL - 36), "72 box head hits the ceiling at z=%f, expected %f", t.endpos[2], CEIL - 36);
	CHECK(t.fraction > 0 && t.fraction < 1, "ceiling trace fraction %f", t.fraction);

	/* nothing in the way: full move, no hit */
	t = go (-36, 36, 0, 0, 50, 100, 0, 50);
	CHECK(t.fraction == 1 && !t.startsolid && !t.allsolid, "free move was blocked (fraction %f)", t.fraction);

	/* walls: same slab result as a plain hull-1 box */
	t = go (-36, 36, 0, 0, 50, 400, 0, 50);
	CHECK(near(t.endpos[0], WALL - 16) && t.fraction < 1, "wall stop at x=%f, expected %f", t.endpos[0], WALL - 16);

	/* a diagonal move into floor and wall: whichever is hit first, never past either */
	t = go (-36, 36, 100, 0, 80, 400, 0, -100);
	CHECK(t.endpos[2] >= 36 - 0.1f && t.endpos[0] <= WALL - 16 + 0.1f, "diagonal ended at %f %f", t.endpos[0], t.endpos[2]);

	/* starting inside solid: feet in the floor, head in the ceiling, and clear in between */
	t = go (-36, 36, 0, 0, 30, 0, 0, 30);
	CHECK(t.startsolid, "feet in the floor should be startsolid");
	t = go (-36, 36, 0, 0, 70, 0, 0, 70);
	CHECK(t.startsolid, "head in the ceiling should be startsolid (old 56 box missed this)");
	t = go (-36, 36, 0, 0, 50, 0, 0, 50);
	CHECK(!t.startsolid && !t.allsolid, "clear position reported solid");
	t = go (-36, 36, 0, 0, 36, 0, 0, 36);
	CHECK(!t.startsolid, "standing exactly on the floor is not solid");
	t = go (-36, 36, 0, 0, CEIL - 36.25f, 0, 0, CEIL - 36.25f);
	CHECK(!t.startsolid, "head just under the ceiling is not solid");
	t = go (-36, 36, 0, 0, CEIL - 35.75f, 0, 0, CEIL - 35.75f);
	CHECK(t.startsolid, "head just into the ceiling is solid");
	t = go (-36, 36, 0, 0, 20, 0, 0, 20);
	CHECK(t.startsolid, "fully inside the floor");

	/* ---- ducking player, 36 tall: cannot be smaller than hull 1, stays on the old (feet aligned) path ---- */
	t = go (-18, 18, 0, 0, 80, 0, 0, -100);
	CHECK(near(t.endpos[2], 18), "duck box lands at z=%f, expected 18 (feet on the floor)", t.endpos[2]);
	t = go (-18, 18, 0, 0, 40, 0, 0, 200);
	CHECK(near(t.endpos[2], CEIL - 38), "duck box ceiling (56 tall, feet aligned) at z=%f, expected %f", t.endpos[2], CEIL - 38);

	/* ---- stock monsters (64 tall, -24..40) keep the old behaviour: hull 1 aligned at the feet ---- */
	t = go (-24, 40, 0, 0, 50, 0, 0, 200);
	CHECK(near(t.endpos[2], CEIL - 32), "64 tall monster box ceiling at z=%f, expected %f", t.endpos[2], CEIL - 32);

	/* ---- very tall box: three slabs ---- */
	t = go (-65, 65, 0, 0, 80, 0, 0, -100);
	CHECK(near(t.endpos[2], 65), "130 box lands at z=%f, expected 65", t.endpos[2]);
	t = go (-65, 65, 0, 0, 20, 0, 0, 300);
	CHECK(near(t.endpos[2], CEIL - 65) || t.startsolid, "130 box hits ceiling at z=%f", t.endpos[2]);

	/* sweep many random positions: the tall result must equal an explicit AND of two hull-1 boxes */
	srand (1);
	for (z = 0; z < 20000; z++)
	{
		float sx = (float)(rand() % 300), sz = (float)(rand() % 160 - 20);
		float ex = (float)(rand() % 300), ez = (float)(rand() % 160 - 20);
		trace_t a, b, c;
		a = go (-36, 20, sx, 0, sz, ex, 0, ez);	/* lower slab */
		b = go (-20, 36, sx, 0, sz, ex, 0, ez);	/* upper slab */
		c = go (-36, 36, sx, 0, sz, ex, 0, ez);
		CHECK(c.fraction == (a.fraction < b.fraction ? a.fraction : b.fraction),
			"tall fraction %f != min(%f, %f) from (%f,%f) to (%f,%f)", c.fraction, a.fraction, b.fraction, sx, sz, ex, ez);
		CHECK(c.startsolid == (a.startsolid || b.startsolid), "startsolid mismatch");
		if (failures > 10) break;
	}

	printf("hull_test: %d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
