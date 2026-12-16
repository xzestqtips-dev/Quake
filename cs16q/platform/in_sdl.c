/*
 * cs16q: SDL3 input: keyboard, mouse, and a first-pass touch layout.
 *
 * Touch (landscape, normalised coordinates):
 *   left 40% of the screen   floating move stick (anchored where the finger lands)
 *   right side, free area    look
 *   buttons                  FIRE / JUMP / DUCK / NEXT WEAPON, MENU (top left)
 *   menus and console        tap the top third = up, bottom third = down, middle = enter
 * Buttons send AUX keys that IN_Init binds, so they follow the usual +attack / +jump / ... commands.
 * Menus and console: on-screen UP / DOWN / LEFT / RIGHT / OK / BACK buttons (same finger machinery as game buttons).
 * IN_DrawTouch() draws all of it; call it from SCR_UpdateScreen (patches/0002-touch-overlay.patch).
 */
#include <SDL3/SDL.h>
#include "quakedef.h"

extern SDL_Window *VID_GetWindow (void);
extern void VID_GetSize (int *w, int *h);

cvar_t	touch_look = {"touch_look", "0.35", true};		/* degrees of turn per pixel of finger travel */
cvar_t	touch_deadzone = {"touch_deadzone", "0.015"};
cvar_t	in_mouse = {"in_mouse", "1", false};

static float mouse_dx, mouse_dy;
static qboolean relative_on = false;

/* ---- touch state ---- */
#define MAX_FINGERS 10
enum { F_NONE, F_MOVE, F_LOOK, F_BUTTON, F_MENU };
typedef struct { SDL_FingerID id; int role; int key; float x0, y0, x, y, px, py; } finger_t;
static finger_t fingers[MAX_FINGERS];
static float look_dx, look_dy;		/* accumulated look delta in pixels since the last IN_Move */

typedef struct { float x0, y0, x1, y1; int key; const char *label; } tbutton_t;
static const tbutton_t tbuttons[] = {		/* in game */
	{ 0.80f, 0.50f, 0.98f, 0.78f, K_AUX1, "FIRE" },
	{ 0.80f, 0.80f, 0.98f, 0.98f, K_AUX2, "JUMP" },
	{ 0.64f, 0.80f, 0.78f, 0.98f, K_AUX3, "DUCK" },
	{ 0.64f, 0.52f, 0.78f, 0.74f, K_AUX4, "WPN" },
	{ 0.00f, 0.00f, 0.10f, 0.14f, K_ESCAPE, "MENU" },
};
static const tbutton_t mbuttons[] = {		/* menus and console */
	{ 0.00f, 0.00f, 0.12f, 0.14f, K_ESCAPE, "BACK" },
	{ 0.84f, 0.12f, 0.98f, 0.34f, K_UPARROW, "UP" },
	{ 0.84f, 0.38f, 0.98f, 0.60f, K_ENTER, "OK" },
	{ 0.84f, 0.64f, 0.98f, 0.86f, K_DOWNARROW, "DOWN" },
	{ 0.66f, 0.38f, 0.82f, 0.60f, K_RIGHTARROW, "RIGHT" },
	{ 0.50f, 0.38f, 0.64f, 0.60f, K_LEFTARROW, "LEFT" },
};
#define NUM_TBUTTONS (sizeof tbuttons / sizeof tbuttons[0])
#define NUM_MBUTTONS (sizeof mbuttons / sizeof mbuttons[0])

static finger_t *FindFinger (SDL_FingerID id)
{
	int i;
	for (i = 0; i < MAX_FINGERS; i++) if (fingers[i].role != F_NONE && fingers[i].id == id) return &fingers[i];
	return NULL;
}

static finger_t *NewFinger (SDL_FingerID id)
{
	int i;
	for (i = 0; i < MAX_FINGERS; i++) if (fingers[i].role == F_NONE) { fingers[i].id = id; return &fingers[i]; }
	return NULL;
}

static int XlateKey (SDL_Keycode k)
{
	if (k >= 32 && k < 127) return (int)k;		/* SDL letters are already lowercase ASCII, like Quake's */
	switch (k)
	{
	case SDLK_RETURN: case SDLK_KP_ENTER: return K_ENTER;
	case SDLK_ESCAPE: return K_ESCAPE;
	case SDLK_TAB: return K_TAB;
	case SDLK_BACKSPACE: return K_BACKSPACE;
	case SDLK_UP: return K_UPARROW;
	case SDLK_DOWN: return K_DOWNARROW;
	case SDLK_LEFT: return K_LEFTARROW;
	case SDLK_RIGHT: return K_RIGHTARROW;
	case SDLK_LALT: case SDLK_RALT: return K_ALT;
	case SDLK_LCTRL: case SDLK_RCTRL: return K_CTRL;
	case SDLK_LSHIFT: case SDLK_RSHIFT: return K_SHIFT;
	case SDLK_F1: return K_F1;   case SDLK_F2: return K_F2;   case SDLK_F3: return K_F3;
	case SDLK_F4: return K_F4;   case SDLK_F5: return K_F5;   case SDLK_F6: return K_F6;
	case SDLK_F7: return K_F7;   case SDLK_F8: return K_F8;   case SDLK_F9: return K_F9;
	case SDLK_F10: return K_F10; case SDLK_F11: return K_F11; case SDLK_F12: return K_F12;
	case SDLK_INSERT: return K_INS;
	case SDLK_DELETE: return K_DEL;
	case SDLK_PAGEDOWN: return K_PGDN;
	case SDLK_PAGEUP: return K_PGUP;
	case SDLK_HOME: return K_HOME;
	case SDLK_END: return K_END;
	case SDLK_PAUSE: return K_PAUSE;
	case SDLK_AC_BACK: return K_ESCAPE;		/* Android back button */
	}
	return 0;
}

static void TouchDown (SDL_FingerID id, float x, float y)
{
	finger_t *f = NewFinger (id);
	unsigned i;

	if (!f) return;
	f->x0 = f->px = f->x = x; f->y0 = f->py = f->y = y;

	if (key_dest != key_game)
	{	/* menu / console: on-screen buttons; anywhere else does nothing */
		for (i = 0; i < NUM_MBUTTONS; i++)
			if (x >= mbuttons[i].x0 && x <= mbuttons[i].x1 && y >= mbuttons[i].y0 && y <= mbuttons[i].y1)
			{
				f->role = F_BUTTON;
				f->key = mbuttons[i].key;
				Key_Event (f->key, true);
				return;
			}
		f->role = F_MENU;
		return;
	}
	for (i = 0; i < NUM_TBUTTONS; i++)
		if (x >= tbuttons[i].x0 && x <= tbuttons[i].x1 && y >= tbuttons[i].y0 && y <= tbuttons[i].y1)
		{
			f->role = F_BUTTON;
			f->key = tbuttons[i].key;
			Key_Event (f->key, true);
			return;
		}
	f->role = (x < 0.40f) ? F_MOVE : F_LOOK;
}

static void TouchUp (SDL_FingerID id)
{
	finger_t *f = FindFinger (id);
	if (!f) return;

	if (f->role == F_BUTTON)
		Key_Event (f->key, false);
	f->role = F_NONE;
}

static void TouchMotion (SDL_FingerID id, float x, float y)
{
	int w, h;
	finger_t *f = FindFinger (id);
	if (!f) return;

	VID_GetSize (&w, &h);
	f->px = f->x; f->py = f->y;
	f->x = x; f->y = y;
	if (f->role == F_LOOK)
	{
		look_dx += (f->x - f->px) * w;
		look_dy += (f->y - f->py) * h;
	}
}

void Sys_SendKeyEvents (void)
{
	SDL_Event e;
	int k;

	while (SDL_PollEvent (&e))
	{
		switch (e.type)
		{
		case SDL_EVENT_QUIT:
			Sys_Quit ();
			break;
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP:
			if (e.key.repeat) break;
			k = XlateKey (e.key.key);
			if (k) Key_Event (k, e.type == SDL_EVENT_KEY_DOWN);
			break;
		case SDL_EVENT_MOUSE_MOTION:
			if (relative_on) { mouse_dx += e.motion.xrel; mouse_dy += e.motion.yrel; }
			break;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			k = e.button.button == SDL_BUTTON_LEFT ? K_MOUSE1 : e.button.button == SDL_BUTTON_RIGHT ? K_MOUSE2 :
				e.button.button == SDL_BUTTON_MIDDLE ? K_MOUSE3 : 0;
			if (k) Key_Event (k, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
			break;
		case SDL_EVENT_FINGER_DOWN:   TouchDown (e.tfinger.fingerID, e.tfinger.x, e.tfinger.y); break;
		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_CANCELED: TouchUp (e.tfinger.fingerID); break;
		case SDL_EVENT_FINGER_MOTION: TouchMotion (e.tfinger.fingerID, e.tfinger.x, e.tfinger.y); break;
		}
	}
}

void IN_Init (void)
{
	Cvar_RegisterVariable (&in_mouse);
	Cvar_RegisterVariable (&touch_look);
	Cvar_RegisterVariable (&touch_deadzone);
	memset (fingers, 0, sizeof fingers);

	/* touch buttons send AUX keys: give them their commands */
	Cbuf_AddText ("bind AUX1 +attack\nbind AUX2 +jump\nbind AUX3 +duck\nbind AUX4 \"impulse 10\"\n");
}

void IN_Shutdown (void)
{
	if (relative_on && VID_GetWindow ()) SDL_SetWindowRelativeMouseMode (VID_GetWindow (), false);
	relative_on = false;
}

void IN_Commands (void)
{
	/* the mouse is captured while playing and free in menus / the console */
	SDL_Window *w = VID_GetWindow ();
	qboolean want = in_mouse.value && key_dest == key_game && !cls.demoplayback;

	if (w && want != relative_on)
	{
		SDL_SetWindowRelativeMouseMode (w, want);
		relative_on = want;
		mouse_dx = mouse_dy = 0;
	}
}

void IN_ClearStates (void)
{
	int i;
	for (i = 0; i < MAX_FINGERS; i++)
		if (fingers[i].role == F_BUTTON) Key_Event (fingers[i].key, false);
	memset (fingers, 0, sizeof fingers);
	mouse_dx = mouse_dy = look_dx = look_dy = 0;
}

void Force_CenterView_f (void)
{
	cl.viewangles[PITCH] = 0;
}

void IN_Move (usercmd_t *cmd)
{
	int i, w, h;
	float aspect, dz = touch_deadzone.value;

	/* mouse */
	if (relative_on && (mouse_dx || mouse_dy))
	{
		float sens = sensitivity.value * CSFX_SensScale ();	/* cs16q: slower while zoomed */
		float mx = mouse_dx * sens, my = mouse_dy * sens;
		cl.viewangles[YAW] -= m_yaw.value * mx;
		if (in_mlook.state & 1) V_StopPitchDrift ();
		if ((in_mlook.state & 1) && !(in_strafe.state & 1))
		{
			cl.viewangles[PITCH] += m_pitch.value * my;
			if (cl.viewangles[PITCH] > 80) cl.viewangles[PITCH] = 80;
			if (cl.viewangles[PITCH] < -70) cl.viewangles[PITCH] = -70;
		}
		else if ((in_strafe.state & 1) && noclip_anglehack)
			cmd->upmove -= m_forward.value * my;
		else
			cmd->forwardmove -= m_forward.value * my;
	}
	mouse_dx = mouse_dy = 0;

	/* touch */
	VID_GetSize (&w, &h);
	aspect = h ? (float)w / (float)h : 1.f;
	for (i = 0; i < MAX_FINGERS; i++)
	{
		finger_t *f = &fingers[i];
		if (f->role == F_MOVE)
		{
			float dx = (f->x - f->x0) * aspect, dy = f->y - f->y0;		/* in screen-height units */
			float R = 0.16f, side, fwd;
			side = dx / R; fwd = -dy / R;
			if (side > 1) side = 1; if (side < -1) side = -1;
			if (fwd > 1) fwd = 1; if (fwd < -1) fwd = -1;
			if (fabs (side) < dz / R) side = 0;
			if (fabs (fwd) < dz / R) fwd = 0;
			cmd->sidemove += cl_sidespeed.value * side;
			cmd->forwardmove += cl_forwardspeed.value * fwd;
		}
	}
	if (look_dx || look_dy)
	{
		cl.viewangles[YAW] -= look_dx * touch_look.value;
		cl.viewangles[PITCH] += look_dy * touch_look.value;
		if (cl.viewangles[PITCH] > 80) cl.viewangles[PITCH] = 80;
		if (cl.viewangles[PITCH] < -70) cl.viewangles[PITCH] = -70;
		look_dx = look_dy = 0;
	}
}

/* ---- overlay ---- */
static void Box (float x0, float y0, float x1, float y1, float r, float g, float b, float a)
{
	glColor4f (r, g, b, a);
	glBegin (GL_QUADS);
	glVertex2f (x0, y0); glVertex2f (x1, y0); glVertex2f (x1, y1); glVertex2f (x0, y1);
	glEnd ();
}

static void Disc (float cx, float cy, float rad, float a)
{
	int i;
	glColor4f (1, 1, 1, a);
	glBegin (GL_TRIANGLE_FAN);
	glVertex2f (cx, cy);
	for (i = 0; i <= 16; i++)
		glVertex2f (cx + rad * cos (i * 3.14159265f / 8), cy + rad * sin (i * 3.14159265f / 8));
	glEnd ();
}

static qboolean KeyHeld (int key)
{
	int i;
	for (i = 0; i < MAX_FINGERS; i++)
		if (fingers[i].role == F_BUTTON && fingers[i].key == key) return true;
	return false;
}

static void DrawButtons (const tbutton_t *tb, int n)
{
	int i, len;
	float x0, y0, x1, y1;
	for (i = 0; i < n; i++)
	{
		qboolean down = KeyHeld (tb[i].key);
		x0 = tb[i].x0 * vid.width; x1 = tb[i].x1 * vid.width;
		y0 = tb[i].y0 * vid.height; y1 = tb[i].y1 * vid.height;
		glDisable (GL_TEXTURE_2D);
		Box (x0, y0, x1, y1, 1, 1, 1, down ? 0.35f : 0.12f);
		Box (x0, y0, x1, y0 + 1, 1, 1, 1, 0.5f);			/* thin outline */
		Box (x0, y1 - 1, x1, y1, 1, 1, 1, 0.5f);
		Box (x0, y0, x0 + 1, y1, 1, 1, 1, 0.5f);
		Box (x1 - 1, y0, x1, y1, 1, 1, 1, 0.5f);
		glEnable (GL_TEXTURE_2D);
		glColor4f (1, 1, 1, 1);
		for (len = 0; tb[i].label[len]; len++) ;
		Draw_String ((int)((x0 + x1) * 0.5f - len * 4), (int)((y0 + y1) * 0.5f - 4), (char *)tb[i].label);
	}
}

/* Called from SCR_UpdateScreen after the menu / console, in 2D (vid.width x vid.height). */
void IN_DrawTouch (void)
{
	int i;

	glEnable (GL_BLEND);
	glDisable (GL_ALPHA_TEST);
	if (key_dest != key_game)
		DrawButtons (mbuttons, NUM_MBUTTONS);
	else
	{
		DrawButtons (tbuttons, NUM_TBUTTONS);
		glDisable (GL_TEXTURE_2D);
		for (i = 0; i < MAX_FINGERS; i++)
			if (fingers[i].role == F_MOVE)
			{	/* stick: base where the finger landed, knob clamped to the ring */
				float aspect = (float)vid.width / (float)vid.height;
				float R = 0.16f, dx = (fingers[i].x - fingers[i].x0) * aspect, dy = fingers[i].y - fingers[i].y0;
				float len = sqrt (dx * dx + dy * dy);
				float rpx = R * vid.height;
				if (len > R) { dx *= R / len; dy *= R / len; }
				Disc (fingers[i].x0 * vid.width, fingers[i].y0 * vid.height, rpx, 0.12f);
				Disc (fingers[i].x0 * vid.width + dx * vid.height, fingers[i].y0 * vid.height + dy * vid.height, rpx * 0.4f, 0.35f);
			}
		glEnable (GL_TEXTURE_2D);
	}
	glColor4f (1, 1, 1, 1);
	glDisable (GL_BLEND);
	glEnable (GL_ALPHA_TEST);
}
