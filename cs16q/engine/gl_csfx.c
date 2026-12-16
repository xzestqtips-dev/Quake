/*
 * gl_csfx.c - client side CS effects: sniper scope (zoom FOV + overlay), bullet decals, muzzle flash glow.
 *
 * Scope: the server (sv_wpn.c) stuffs "cs_zoomfov <deg>;cs_zoomscope <0|1>" whenever the zoom of the weapon in hand changes.
 *   CSFX_Fov()        the FOV to render with (gl_screen.c SCR_CalcRefdef)
 *   CSFX_ZoomFov()    0 when not zoomed (view model is hidden while zoomed)
 *   CSFX_ScopeOverlay() 1 when the black scope overlay replaces the crosshair
 *   CSFX_DrawScope()  black mask with a circular hole and a thin cross, drawn in 2D after the 3D view
 *   CSFX_SensScale()  mouse sensitivity factor while zoomed (zoom FOV / normal FOV)
 *
 * Decals: the server sends TE_CSDECAL (position + normal) for bullets that hit the world.
 *   CSFX_AddDecal / CSFX_DrawDecals / CSFX_Reset (new map clears them and the zoom)
 *
 * Muzzle flash: gl_studio.c calls CSFX_DrawFlash with the world position of the model's muzzle attachment on a 5001 event.
 *
 * Cvars: cs_decals 1, cs_flash 1.  The textures are generated here, no files are needed.
 */
#include "quakedef.h"

extern cvar_t	scr_fov;
extern vrect_t	scr_vrect;

cvar_t	cs_zoomfov = {"cs_zoomfov", "0"};		// set by the server
cvar_t	cs_zoomscope = {"cs_zoomscope", "0"};	// set by the server
cvar_t	cs_decals = {"cs_decals", "1", true};
cvar_t	cs_flash = {"cs_flash", "1", true};

static int		decaltex, flashtex;

#define MAX_CDECALS	256

typedef struct
{
	vec3_t	org, right, up;
} cdecal_t;

static cdecal_t	decals[MAX_CDECALS];
static int		ndecals, nextdecal;

/*
==================
Textures: 16x16 bullet hole (dark centre, soft edge) and 32x32 additive glow.
==================
*/
static int CSFX_MakeTexture (int size, int kind)
{
	byte	*px;
	int		x, y, tex;
	float	dx, dy, r, a;

	px = malloc (size * size * 4);
	if (!px)
		return 0;
	for (y = 0; y < size; y++)
		for (x = 0; x < size; x++)
		{
			byte	*o = px + (y * size + x) * 4;

			dx = ((float)x + 0.5f) / size * 2.0f - 1.0f;
			dy = ((float)y + 0.5f) / size * 2.0f - 1.0f;
			r = (float)sqrt (dx * dx + dy * dy);
			if (kind == 0)		// bullet hole
			{
				a = r < 0.35f ? 1.0f : (r < 0.9f ? (0.9f - r) / 0.55f : 0.0f);
				o[0] = 28; o[1] = 26; o[2] = 24;
				o[3] = (byte)(a * 235);
			}
			else				// glow: warm white, falls off to black (added to the scene)
			{
				a = 1.0f - r;
				if (a < 0) a = 0;
				a = a * a;
				o[0] = (byte)(255 * a); o[1] = (byte)(215 * a); o[2] = (byte)(130 * a);
				o[3] = 255;
			}
		}
	tex = texture_extension_number++;
	GL_Bind (tex);
	glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	free (px);
	return tex;
}

void CSFX_Init (void)
{
	Cvar_RegisterVariable (&cs_zoomfov);
	Cvar_RegisterVariable (&cs_zoomscope);
	Cvar_RegisterVariable (&cs_decals);
	Cvar_RegisterVariable (&cs_flash);
}

// textures are made on first use, when there is a GL context
static void CSFX_EnsureTextures (void)
{
	if (!decaltex)
		decaltex = CSFX_MakeTexture (16, 0);
	if (!flashtex)
		flashtex = CSFX_MakeTexture (32, 1);
}

void CSFX_Reset (void)
{
	ndecals = nextdecal = 0;
	Cvar_SetValue ("cs_zoomfov", 0);
	Cvar_SetValue ("cs_zoomscope", 0);
}

/*
==================
Scope
==================
*/
float CSFX_ZoomFov (void)
{
	return cs_zoomfov.value >= 1 && cs_zoomfov.value < 180 ? cs_zoomfov.value : 0;
}

float CSFX_Fov (float base)
{
	float	z = CSFX_ZoomFov ();

	return z ? z : base;
}

int CSFX_ScopeOverlay (void)
{
	return CSFX_ZoomFov () && cs_zoomscope.value && cl.stats[STAT_HEALTH] > 0;
}

float CSFX_SensScale (void)
{
	float	z = CSFX_ZoomFov ();

	if (!z || scr_fov.value < 1)
		return 1.0f;
	return z / scr_fov.value;
}

#define SCOPE_SEGMENTS	72

void CSFX_DrawScope (void)
{
	float	cx, cy, r, outer, a;
	int		i;

	if (!CSFX_ScopeOverlay ())
		return;
	cx = scr_vrect.x + scr_vrect.width * 0.5f;
	cy = scr_vrect.y + scr_vrect.height * 0.5f;
	r = (scr_vrect.height < scr_vrect.width ? scr_vrect.height : scr_vrect.width) * 0.5f;
	outer = (float)(vid.width + vid.height);

	glDisable (GL_TEXTURE_2D);
	glColor4f (0, 0, 0, 1);
	glBegin (GL_TRIANGLE_STRIP);
	for (i = 0; i <= SCOPE_SEGMENTS; i++)
	{
		a = (float)i * (2.0f * (float)M_PI / SCOPE_SEGMENTS);
		glVertex2f (cx + r * (float)cos (a), cy + r * (float)sin (a));
		glVertex2f (cx + outer * (float)cos (a), cy + outer * (float)sin (a));
	}
	glEnd ();
	// thin cross through the centre, spanning the circle
	glBegin (GL_QUADS);
	glVertex2f (cx - r, cy - 0.5f);  glVertex2f (cx + r, cy - 0.5f);
	glVertex2f (cx + r, cy + 0.5f);  glVertex2f (cx - r, cy + 0.5f);
	glVertex2f (cx - 0.5f, cy - r);  glVertex2f (cx + 0.5f, cy - r);
	glVertex2f (cx + 0.5f, cy + r);  glVertex2f (cx - 0.5f, cy + r);
	glEnd ();
	glColor4f (1, 1, 1, 1);
	glEnable (GL_TEXTURE_2D);
}

/*
==================
Decals
==================
*/
void CSFX_AddDecal (vec3_t org, vec3_t normal)
{
	cdecal_t	*d;
	vec3_t		n, t, b, ref;
	float		len, size;

	VectorCopy (normal, n);
	len = (float)sqrt (DotProduct (n, n));
	if (len < 0.5f)
		return;
	VectorScale (n, 1.0f / len, n);

	if (n[2] > 0.9f || n[2] < -0.9f)
	{
		ref[0] = 1; ref[1] = 0; ref[2] = 0;
	}
	else
	{
		ref[0] = 0; ref[1] = 0; ref[2] = 1;
	}
	CrossProduct (n, ref, t);
	VectorNormalize (t);
	CrossProduct (n, t, b);

	size = 2.0f + (float)(rand () & 7) * 0.15f;		// half size in units
	d = &decals[nextdecal];
	nextdecal = (nextdecal + 1) % MAX_CDECALS;
	if (ndecals < MAX_CDECALS)
		ndecals++;
	VectorMA (org, 0.3f, n, d->org);					// just off the wall
	VectorScale (t, size, d->right);
	VectorScale (b, size, d->up);
}

void CSFX_DrawDecals (void)
{
	int		i;
	vec3_t	v, p;
	float	maxdist2 = 1024.0f * 1024.0f;

	if (!cs_decals.value || !ndecals || !r_drawentities.value)
		return;
	CSFX_EnsureTextures ();
	if (!decaltex)
		return;

	GL_Bind (decaltex);
	glEnable (GL_BLEND);
	glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glTexEnvf (GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	glDepthMask (0);
	glEnable (GL_POLYGON_OFFSET_FILL);
	glPolygonOffset (-1, -2);
	glColor4f (1, 1, 1, 1);
	glBegin (GL_QUADS);
	for (i = 0; i < ndecals; i++)
	{
		const cdecal_t	*d = &decals[i];

		VectorSubtract (d->org, r_origin, v);
		if (DotProduct (v, v) > maxdist2)
			continue;
		VectorSubtract (d->org, d->right, p);  VectorSubtract (p, d->up, p);
		glTexCoord2f (0, 0);  glVertex3fv (p);
		VectorAdd (d->org, d->right, p);  VectorSubtract (p, d->up, p);
		glTexCoord2f (1, 0);  glVertex3fv (p);
		VectorAdd (d->org, d->right, p);  VectorAdd (p, d->up, p);
		glTexCoord2f (1, 1);  glVertex3fv (p);
		VectorSubtract (d->org, d->right, p);  VectorAdd (p, d->up, p);
		glTexCoord2f (0, 1);  glVertex3fv (p);
	}
	glEnd ();
	glDisable (GL_POLYGON_OFFSET_FILL);
	glDepthMask (1);
	glDisable (GL_BLEND);
	glTexEnvf (GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

/*
==================
Muzzle flash: a camera facing additive glow at `pos` (world space), `size` = half width in units.
Called from inside R_DrawViewModel, so the depth range is already the view model's.
==================
*/
void CSFX_DrawFlash (vec3_t pos, float size)
{
	vec3_t	r, u, p;

	if (!cs_flash.value)
		return;
	CSFX_EnsureTextures ();
	if (!flashtex)
		return;
	VectorScale (vright, size, r);
	VectorScale (vup, size, u);

	GL_Bind (flashtex);
	glEnable (GL_BLEND);
	glBlendFunc (GL_ONE, GL_ONE);
	glTexEnvf (GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	glDepthMask (0);
	glColor4f (1, 1, 1, 1);
	glBegin (GL_QUADS);
	VectorSubtract (pos, r, p);  VectorSubtract (p, u, p);
	glTexCoord2f (0, 0);  glVertex3fv (p);
	VectorAdd (pos, r, p);  VectorSubtract (p, u, p);
	glTexCoord2f (1, 0);  glVertex3fv (p);
	VectorAdd (pos, r, p);  VectorAdd (p, u, p);
	glTexCoord2f (1, 1);  glVertex3fv (p);
	VectorSubtract (pos, r, p);  VectorAdd (p, u, p);
	glTexCoord2f (0, 1);  glVertex3fv (p);
	glEnd ();
	glDepthMask (1);
	glDisable (GL_BLEND);
	glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glTexEnvf (GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}
