/* cs16q: studio model bone setup (animation sampling, blending, bone controllers -> matrices).
 * No engine dependencies. Follows the GoldSrc studio renderer's math, but never reads past the
 * animation runs Studio_Validate checked: the "next frame" is chosen explicitly instead of reading
 * on into whatever follows the last run. */
#include <math.h>
#include <string.h>
#include "studio.h"

#define S_X   0x0001
#define S_Y   0x0002
#define S_Z   0x0004
#define S_XR  0x0008
#define S_YR  0x0010
#define S_ZR  0x0020
#define S_TYPES  0x7FFF
#define S_RLOOP  0x8000

#define PI_F 3.14159265358979f

static void angle_quat (const float a[3], float q[4])
{
	float sr = sinf (a[0] * 0.5f), cr = cosf (a[0] * 0.5f);
	float sp = sinf (a[1] * 0.5f), cp = cosf (a[1] * 0.5f);
	float sy = sinf (a[2] * 0.5f), cy = cosf (a[2] * 0.5f);
	q[0] = sr * cp * cy - cr * sp * sy;
	q[1] = cr * sp * cy + sr * cp * sy;
	q[2] = cr * cp * sy - sr * sp * cy;
	q[3] = cr * cp * cy + sr * sp * sy;
}

static void quat_slerp (const float p[4], const float q0[4], float t, float qt[4])
{
	float q[4], a = 0, b = 0, cosom, sclp, sclq;
	int i;
	for (i = 0; i < 4; i++) { a += (p[i] - q0[i]) * (p[i] - q0[i]); b += (p[i] + q0[i]) * (p[i] + q0[i]); q[i] = q0[i]; }
	if (a > b) for (i = 0; i < 4; i++) q[i] = -q[i];
	cosom = p[0]*q[0] + p[1]*q[1] + p[2]*q[2] + p[3]*q[3];
	if (1.0f + cosom > 0.00000001f)
	{
		if (1.0f - cosom > 0.00000001f)
		{
			float omega = acosf (cosom), sinom = sinf (omega);
			sclp = sinf ((1.0f - t) * omega) / sinom;
			sclq = sinf (t * omega) / sinom;
		}
		else { sclp = 1.0f - t; sclq = t; }
		for (i = 0; i < 4; i++) qt[i] = sclp * p[i] + sclq * q[i];
	}
	else
	{
		float r[4];			/* qt may alias p */
		r[0] = -p[1]; r[1] = p[0]; r[2] = -p[3]; r[3] = p[2];
		sclp = sinf ((1.0f - t) * 0.5f * PI_F);
		sclq = sinf (t * 0.5f * PI_F);
		for (i = 0; i < 3; i++) r[i] = sclp * p[i] + sclq * r[i];
		for (i = 0; i < 4; i++) qt[i] = r[i];
	}
}

static void quat_matrix (const float q[4], float m[3][4])
{
	m[0][0] = 1.0f - 2.0f*q[1]*q[1] - 2.0f*q[2]*q[2];
	m[1][0] = 2.0f*q[0]*q[1] + 2.0f*q[3]*q[2];
	m[2][0] = 2.0f*q[0]*q[2] - 2.0f*q[3]*q[1];
	m[0][1] = 2.0f*q[0]*q[1] - 2.0f*q[3]*q[2];
	m[1][1] = 1.0f - 2.0f*q[0]*q[0] - 2.0f*q[2]*q[2];
	m[2][1] = 2.0f*q[1]*q[2] + 2.0f*q[3]*q[0];
	m[0][2] = 2.0f*q[0]*q[2] + 2.0f*q[3]*q[1];
	m[1][2] = 2.0f*q[1]*q[2] - 2.0f*q[3]*q[0];
	m[2][2] = 1.0f - 2.0f*q[0]*q[0] - 2.0f*q[1]*q[1];
}

static void mat_concat (const float a[3][4], const float b[3][4], float o[3][4])
{
	int i, j;
	for (i = 0; i < 3; i++)
	{
		for (j = 0; j < 3; j++)
			o[i][j] = a[i][0]*b[0][j] + a[i][1]*b[1][j] + a[i][2]*b[2][j];
		o[i][3] = a[i][0]*b[0][3] + a[i][1]*b[1][3] + a[i][2]*b[2][3] + a[i][3];
	}
}

/* controller values (0..255) -> per-controller adjustment, indexed like the controller table */
static void calc_adj (const studio_t *s, const unsigned char ctl[4], unsigned char mouth, float adj[STUDIO_MAXCONTROLLERS])
{
	const studiohdr_t *h = STUDIO_HDR (s);
	const mstudiobonecontroller_t *c = (const mstudiobonecontroller_t *)(s->data + h->bonecontrollerindex);
	int j;
	for (j = 0; j < h->numbonecontrollers; j++, c++)
	{
		int i = c->index;
		float v;
		if (i <= 3)
		{
			if (i < 0) { adj[j] = 0; continue; }
			if (c->type & S_RLOOP) v = ctl[i] * (360.0f / 256.0f) + c->start;
			else
			{
				v = ctl[i] / 255.0f;
				v = (1.0f - v) * c->start + v * c->end;
			}
		}
		else
		{
			v = mouth / 64.0f;
			if (v > 1.0f) v = 1.0f;
			v = (1.0f - v) * c->start + v * c->end;
		}
		switch (c->type & S_TYPES)
		{
		case S_XR: case S_YR: case S_ZR: adj[j] = v * (PI_F / 180.0f); break;
		default: adj[j] = v; break;
		}
	}
}

/* frame -> (f0, f1, t) inside [0, numframes-1] */
static void frame_pair (const mstudioseqdesc_t *q, float frame, int *f0, int *f1, float *t)
{
	int n = q->numframes, i;
	if (!(frame >= 0.0f)) frame = 0.0f;			/* also catches NaN */
	if (frame > 1.0e6f) frame = 0.0f;
	if (q->flags & STUDIO_LOOPING)
		frame = fmodf (frame, (float)n);
	else if (frame > (float)(n - 1))
		frame = (float)(n - 1);
	i = (int)frame;
	if (i > n - 1) i = n - 1;
	*f0 = i;
	*t = frame - (float)i;
	if (i + 1 < n) *f1 = i + 1;
	else *f1 = (q->flags & STUDIO_LOOPING) ? 0 : i;
}

/* local position + rotation of one bone for one animation */
static void calc_bone (const mstudiobone_t *b, const mstudioanim_t *a, int f0, int f1, float t,
	const float adj[STUDIO_MAXCONTROLLERS], float pos[3], float quat[4])
{
	float ang0[3], ang1[3], q0[4], q1[4];
	int j;

	for (j = 0; j < 3; j++)
	{
		float p = b->value[j];
		if (a->offset[j])
		{
			float v0 = Studio_AnimValue (a, j, f0), v1 = Studio_AnimValue (a, j, f1);
			p += (v0 * (1.0f - t) + v1 * t) * b->scale[j];
		}
		if (b->bonecontroller[j] != -1) p += adj[b->bonecontroller[j]];
		pos[j] = p;

		ang0[j] = ang1[j] = b->value[j + 3];
		if (a->offset[j + 3])
		{
			ang0[j] += Studio_AnimValue (a, j + 3, f0) * b->scale[j + 3];
			ang1[j] += Studio_AnimValue (a, j + 3, f1) * b->scale[j + 3];
		}
		if (b->bonecontroller[j + 3] != -1)
		{
			ang0[j] += adj[b->bonecontroller[j + 3]];
			ang1[j] += adj[b->bonecontroller[j + 3]];
		}
	}
	angle_quat (ang0, q0);
	if (ang0[0] == ang1[0] && ang0[1] == ang1[1] && ang0[2] == ang1[2])
		memcpy (quat, q0, sizeof q0);
	else
	{
		angle_quat (ang1, q1);
		quat_slerp (q0, q1, t, quat);
	}
}

static void sample (const studio_t *s, const mstudioseqdesc_t *q, int blend, int f0, int f1, float t,
	const float adj[STUDIO_MAXCONTROLLERS], studio_pose_t *o)
{
	const studiohdr_t *h = STUDIO_HDR (s);
	const mstudioanim_t *a = Studio_SeqAnims (s, q, blend);
	int i;
	for (i = 0; i < h->numbones; i++)
		calc_bone (Studio_Bone (s, i), a + i, f0, f1, t, adj, o->pos[i], o->quat[i]);
	/* sequences that move the entity: the engine applies that motion, not the bone */
	if ((q->motiontype & (S_X | S_Y | S_Z)) && q->motionbone >= 0 && q->motionbone < h->numbones)
	{
		if (q->motiontype & S_X) o->pos[q->motionbone][0] = 0;
		if (q->motiontype & S_Y) o->pos[q->motionbone][1] = 0;
		if (q->motiontype & S_Z) o->pos[q->motionbone][2] = 0;
	}
}

static void lerp_pose (const studio_pose_t *p, const studio_pose_t *q, float w, int n, studio_pose_t *o)
{
	int i, j;
	for (i = 0; i < n; i++)
	{
		quat_slerp (p->quat[i], q->quat[i], w, o->quat[i]);
		for (j = 0; j < 3; j++) o->pos[i][j] = p->pos[i][j] * (1.0f - w) + q->pos[i][j] * w;
	}
}

void Studio_SamplePose (const studio_t *s, int seq, float frame,
	const unsigned char blend[2], const unsigned char controller[4], unsigned char mouth,
	studio_pose_t *out)
{
	const studiohdr_t *h = STUDIO_HDR (s);
	const mstudioseqdesc_t *q;
	float adj[STUDIO_MAXCONTROLLERS], t;
	int f0, f1, n = h->numbones;
	static studio_pose_t pb, pc, pd;		/* scratch for blends; not reentrant, kept off the stack */

	if (seq < 0 || seq >= h->numseq) seq = 0;
	q = Studio_Seq (s, seq);
	memset (adj, 0, sizeof adj);
	calc_adj (s, controller, mouth, adj);
	frame_pair (q, frame, &f0, &f1, &t);

	sample (s, q, 0, f0, f1, t, adj, out);
	if (q->numblends == 4)
	{
		float wx = blend[0] / 255.0f, wy = blend[1] / 255.0f;
		sample (s, q, 1, f0, f1, t, adj, &pb);
		sample (s, q, 2, f0, f1, t, adj, &pc);
		sample (s, q, 3, f0, f1, t, adj, &pd);
		lerp_pose (out, &pb, wx, n, out);
		lerp_pose (&pc, &pd, wx, n, &pc);
		lerp_pose (out, &pc, wy, n, out);
	}
	else if (q->numblends > 1)
	{
		/* N-way along blend[0]: pose k sits at k/(N-1) */
		float x = blend[0] / 255.0f * (float)(q->numblends - 1);
		int k = (int)x;
		float w;
		if (k > q->numblends - 2) k = q->numblends - 2;
		w = x - (float)k;
		sample (s, q, k, f0, f1, t, adj, out);
		sample (s, q, k + 1, f0, f1, t, adj, &pb);
		lerp_pose (out, &pb, w, n, out);
	}
}

void Studio_BlendPoses (const studio_pose_t *a, const studio_pose_t *b, float w, int numbones, studio_pose_t *out)
{
	if (numbones < 0) numbones = 0;
	if (numbones > STUDIO_MAXBONES) numbones = STUDIO_MAXBONES;
	if (!(w > 0.0f)) w = 0.0f;			/* also catches NaN */
	if (w > 1.0f) w = 1.0f;
	lerp_pose (a, b, w, numbones, out);
}

void Studio_PoseToMatrices (const studio_t *s, const studio_pose_t *pose, float out[STUDIO_MAXBONES][3][4])
{
	int i, n = STUDIO_HDR (s)->numbones;
	for (i = 0; i < n; i++)
	{
		float m[3][4];
		int p = s->bones.parent[i];
		quat_matrix (pose->quat[i], m);
		m[0][3] = pose->pos[i][0]; m[1][3] = pose->pos[i][1]; m[2][3] = pose->pos[i][2];
		if (p < 0) memcpy (out[i], m, sizeof m);
		else mat_concat ((const float (*)[4])out[p], m, out[i]);
	}
}

void Studio_SetupBones (const studio_t *s, int seq, float frame,
	const unsigned char blend[2], const unsigned char controller[4], unsigned char mouth,
	float out[STUDIO_MAXBONES][3][4])
{
	static studio_pose_t pose;
	Studio_SamplePose (s, seq, frame, blend, controller, mouth, &pose);
	Studio_PoseToMatrices (s, &pose, out);
}
