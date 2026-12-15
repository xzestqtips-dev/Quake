/*
 * cs16q: SDL3 window + GL context for GLQuake (replaces gl_vidlinuxglx.c).
 * Desktop: a normal GL context. Android: an ES 2.0 context with gl4es on top, which turns
 * GLQuake's fixed-function OpenGL 1.x calls into GLES2.
 */
#include <SDL3/SDL.h>
#include "quakedef.h"

#ifdef __ANDROID__
#include "gl4esinit.h"
#endif

#define WARP_WIDTH   320
#define WARP_HEIGHT  200

static SDL_Window *win = NULL;
static SDL_GLContext ctx = NULL;
static int scr_width, scr_height;

unsigned short	d_8to16table[256];
unsigned		d_8to24table[256];
unsigned char	d_15to8table[65536];

cvar_t	vid_mode = {"vid_mode","0",false};
cvar_t	gl_ztrick = {"gl_ztrick","1"};

int		texture_mode = GL_LINEAR;
int		texture_extension_number = 1;
float	gldepthmin, gldepthmax;

const char *gl_vendor;
const char *gl_renderer;
const char *gl_version;
const char *gl_extensions;

void (*qglColorTableEXT) (int, int, int, int, int, const void*);
void (*qgl3DfxSetPaletteEXT) (GLuint *);

qboolean is8bit = false;
qboolean isPermedia = false;
qboolean gl_mtexable = false;

/* SDL's window handle is needed by the input code (relative mouse, text input) */
SDL_Window *VID_GetWindow (void) { return win; }
void VID_GetSize (int *w, int *h) { *w = scr_width; *h = scr_height; }

void D_BeginDirectRect (int x, int y, byte *pbitmap, int width, int height) {}
void D_EndDirectRect (int x, int y, int width, int height) {}

void VID_Shutdown (void)
{
	if (ctx) { SDL_GL_DestroyContext (ctx); ctx = NULL; }
	if (win) { SDL_DestroyWindow (win); win = NULL; }
	SDL_QuitSubSystem (SDL_INIT_VIDEO);
}

void VID_ShiftPalette(unsigned char *p)
{
//	VID_SetPalette(p);
}

void	VID_SetPalette (unsigned char *palette)
{
	byte	*pal;
	unsigned r,g,b;
	unsigned v;
	int     r1,g1,b1;
	int		j,k,l,m;
	unsigned short i;
	unsigned	*table;
	FILE *f;
	char s[255];
	int dist, bestdist;

//
// 8 8 8 encoding
//
	pal = palette;
	table = d_8to24table;
	for (i=0 ; i<256 ; i++)
	{
		r = pal[0];
		g = pal[1];
		b = pal[2];
		pal += 3;
		
		v = (255<<24) + (r<<0) + (g<<8) + (b<<16);
		*table++ = v;
	}
	d_8to24table[255] &= 0xffffff;	// 255 is transparent

	for (i=0; i < (1<<15); i++) {
		/* Maps
		000000000000000
		000000000011111 = Red  = 0x1F
		000001111100000 = Blue = 0x03E0
		111110000000000 = Grn  = 0x7C00
		*/
		r = ((i & 0x1F) << 3)+4;
		g = ((i & 0x03E0) >> 2)+4;
		b = ((i & 0x7C00) >> 7)+4;
		pal = (unsigned char *)d_8to24table;
		for (v=0,k=0,bestdist=10000*10000; v<256; v++,pal+=4) {
			r1 = (int)r - (int)pal[0];
			g1 = (int)g - (int)pal[1];
			b1 = (int)b - (int)pal[2];
			dist = (r1*r1)+(g1*g1)+(b1*b1);
			if (dist < bestdist) {
				k=v;
				bestdist = dist;
			}
		}
		d_15to8table[i]=k;
	}
}

qboolean VID_Is8bit (void) { return is8bit; }

void GL_Init (void)
{
	gl_vendor = (const char *) glGetString (GL_VENDOR);
	Con_Printf ("GL_VENDOR: %s\n", gl_vendor);
	gl_renderer = (const char *) glGetString (GL_RENDERER);
	Con_Printf ("GL_RENDERER: %s\n", gl_renderer);
	gl_version = (const char *) glGetString (GL_VERSION);
	Con_Printf ("GL_VERSION: %s\n", gl_version);
	gl_extensions = (const char *) glGetString (GL_EXTENSIONS);
	if (!gl_extensions) gl_extensions = "";

	gl_mtexable = false;		/* no SGIS multitexture through SDL/gl4es: GLQuake takes its single-texture path */

	glClearColor (1,0,0,0);
	glCullFace (GL_FRONT);
	glEnable (GL_TEXTURE_2D);

	glEnable (GL_ALPHA_TEST);
	glAlphaFunc (GL_GREATER, 0.666);

	glPolygonMode (GL_FRONT_AND_BACK, GL_FILL);
	glShadeModel (GL_FLAT);

	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

	glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glTexEnvf (GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

void GL_BeginRendering (int *x, int *y, int *width, int *height)
{
	*x = *y = 0;
	*width = scr_width;
	*height = scr_height;
}

void GL_EndRendering (void)
{
	glFlush ();
	SDL_GL_SwapWindow (win);
}

void VID_Init (unsigned char *palette)
{
	int i, width = 0, height = 0;
	char gldir[MAX_OSPATH];
	SDL_Rect bounds;
	SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY;
	qboolean fullscreen = true;

	Cvar_RegisterVariable (&vid_mode);
	Cvar_RegisterVariable (&gl_ztrick);

	vid.maxwarpwidth = WARP_WIDTH;
	vid.maxwarpheight = WARP_HEIGHT;
	vid.colormap = host_colormap;
	vid.fullbright = 256 - LittleLong (*((int *)vid.colormap + 2048));

	if (COM_CheckParm ("-window")) fullscreen = false;
	if ((i = COM_CheckParm ("-width")) != 0)  width  = atoi (com_argv[i+1]);
	if ((i = COM_CheckParm ("-height")) != 0) height = atoi (com_argv[i+1]);

	SDL_SetHint (SDL_HINT_TOUCH_MOUSE_EVENTS, "0");		/* touch is handled as touch (in_sdl.c) */
	SDL_SetHint (SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
	if (!SDL_InitSubSystem (SDL_INIT_VIDEO))
		Sys_Error ("Couldn't init SDL video: %s", SDL_GetError ());

	if (!width || !height)
	{
		if (SDL_GetDisplayBounds (SDL_GetPrimaryDisplay (), &bounds) && fullscreen)
		{ width = bounds.w; height = bounds.h; }
		else
		{ width = 1280; height = 720; }
	}

	SDL_GL_SetAttribute (SDL_GL_RED_SIZE, 8);
	SDL_GL_SetAttribute (SDL_GL_GREEN_SIZE, 8);
	SDL_GL_SetAttribute (SDL_GL_BLUE_SIZE, 8);
	SDL_GL_SetAttribute (SDL_GL_DEPTH_SIZE, 24);
	SDL_GL_SetAttribute (SDL_GL_DOUBLEBUFFER, 1);
#ifdef __ANDROID__
	SDL_GL_SetAttribute (SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_GL_SetAttribute (SDL_GL_CONTEXT_MAJOR_VERSION, 2);
	SDL_GL_SetAttribute (SDL_GL_CONTEXT_MINOR_VERSION, 0);
	fullscreen = true;
#endif
	if (fullscreen) flags |= SDL_WINDOW_FULLSCREEN;

	win = SDL_CreateWindow ("cs16q", width, height, flags);
	if (!win)
		Sys_Error ("Couldn't create the window: %s", SDL_GetError ());
	ctx = SDL_GL_CreateContext (win);
	if (!ctx)
		Sys_Error ("Couldn't create the GL context: %s", SDL_GetError ());
	SDL_GL_MakeCurrent (win, ctx);
	SDL_GL_SetSwapInterval (1);
#ifdef __ANDROID__
	initialize_gl4es ();		/* after the ES context exists */
#endif

	SDL_GetWindowSizeInPixels (win, &scr_width, &scr_height);

	/* 2D layer: console/menu/HUD size, kept at the screen's aspect */
	if ((i = COM_CheckParm ("-conwidth")) != 0) vid.conwidth = Q_atoi (com_argv[i+1]);
	else vid.conwidth = 640;
	vid.conwidth &= 0xfff8;
	if (vid.conwidth < 320) vid.conwidth = 320;
	vid.conheight = vid.conwidth * scr_height / scr_width;
	if ((i = COM_CheckParm ("-conheight")) != 0) vid.conheight = Q_atoi (com_argv[i+1]);
	if (vid.conheight < 200) vid.conheight = 200;

	if (vid.conheight > scr_height) vid.conheight = scr_height;
	if (vid.conwidth > scr_width) vid.conwidth = scr_width;
	vid.width = vid.conwidth;
	vid.height = vid.conheight;
	vid.aspect = ((float)vid.height / (float)vid.width) * (320.0 / 240.0);
	vid.numpages = 2;

	GL_Init ();

	sprintf (gldir, "%s/glquake", com_gamedir);
	Sys_mkdir (gldir);

	VID_SetPalette (palette);

	Con_SafePrintf ("Video mode %dx%d initialized.\n", scr_width, scr_height);
	vid.recalc_refdef = 1;
}
