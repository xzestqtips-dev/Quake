/* cs16q: CS 1.6 main menu driven by the game's own files.
 *   cstrike/resource/GameMenu.res        which buttons, in which order, and what they do
 *   cstrike/resource/cstrike_english.txt \  "#GameUI_..." -> text (UTF-16 "lang" files)
 *   cstrike/resource/gameui_english.txt  /
 * If GameMenu.res is missing nothing changes: Quake's own menu stays.
 * Hooks into WinQuake/menu.c are described in README.md ("CS menu hook"). */
#include "quakedef.h"
#include "kv.h"

#define RM_MAXITEMS 32

typedef struct { char label[64]; char command[96]; int onlyingame, notsingle, notmulti, onlywhenconnected; } rmitem_t;

static kvdoc_t lang_doc[2];
static const kv_t *lang_tokens[2];
static int lang_count;

static rmitem_t items[RM_MAXITEMS];
static int numitems, sel;
static qboolean loaded;
static kvdoc_t menu_doc;
static float menu_open_time;

qboolean resmenu_active;		/* menu.c: while true, draw/keys go here instead of the Quake main menu */

static int lc (int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static void Lang_Add (const char *path)
{
	byte *raw; char *txt; int n; const kv_t *lang;
	if (lang_count >= 2) return;
	raw = COM_LoadTempFile ((char *)path);
	if (!raw) return;
	txt = KV_ToUtf8 (raw, com_filesize, &n);
	if (!txt) return;
	if (KV_Parse (&lang_doc[lang_count], txt, n))
	{ free (txt); Con_Printf ("resmenu: cannot parse %s\n", path); return; }
	free (txt);
	lang = KV_Child (lang_doc[lang_count].root, "lang");
	lang_tokens[lang_count] = KV_Child (lang, "Tokens");
	if (lang_tokens[lang_count]) lang_count++; else KV_Free (&lang_doc[lang_count]);
}

/* "#GameUI_NewGame" -> localized text without the '&' mnemonic markers; plain text passes through. */
static void Resolve (const char *in, char *out, int size)
{
	const char *s = in; int i, o = 0;
	if (in[0] == '#')
	{
		const kv_t *t = NULL;
		for (i = 0; i < lang_count && !t; i++) t = KV_Child (lang_tokens[i], in + 1);
		if (t && t->val) s = t->val;
		else s = in + 1;
	}
	for (; *s && o < size - 1; s++)
	{
		unsigned char c = (unsigned char)*s;
		if (c == '&') continue;
		if (c >= 0x80) { out[o++] = '?'; while (((unsigned char)s[1] & 0xC0) == 0x80) s++; continue; }   /* UTF-8 -> '?' (8x8 font) */
		out[o++] = (char)c;
	}
	out[o] = 0;
}

void ResMenu_Init (void)
{
	byte *raw; char *txt; int n; const kv_t *root, *c;
	loaded = false; numitems = 0; sel = 0;
	Lang_Add ("resource/cstrike_english.txt");
	Lang_Add ("resource/gameui_english.txt");

	raw = COM_LoadTempFile ("resource/GameMenu.res");
	if (!raw) return;
	txt = KV_ToUtf8 (raw, com_filesize, &n);
	if (!txt) return;
	if (KV_Parse (&menu_doc, txt, n)) { free (txt); Con_Printf ("resmenu: cannot parse GameMenu.res\n"); return; }
	free (txt);
	root = menu_doc.root->child;			/* "GameMenu" { ... } */
	if (!root) { KV_Free (&menu_doc); return; }
	for (c = root->child; c && numitems < RM_MAXITEMS; c = c->next)
	{
		rmitem_t *it = &items[numitems];
		const char *label = KV_Str (c, "label", NULL);
		if (c->val || !label) continue;
		Resolve (label, it->label, sizeof it->label);
		Q_strncpy (it->command, KV_Str (c, "command", ""), sizeof it->command - 1);
		it->command[sizeof it->command - 1] = 0;
		it->onlyingame = KV_Int (c, "OnlyInGame", 0);
		it->notsingle = KV_Int (c, "notsingle", 0);
		it->notmulti = KV_Int (c, "notmulti", 0);
		it->onlywhenconnected = KV_Int (c, "OnlyWhenConnected", 0);
		numitems++;
	}
	loaded = numitems > 0;
	Con_Printf ("resmenu: %d menu items from GameMenu.res, %d language files\n", numitems, lang_count);
}

static qboolean InGame (void) { return cls.state == ca_connected; }

static qboolean Visible (const rmitem_t *it)
{
	qboolean ig = InGame ();
	if (it->onlyingame && !ig) return false;
	if (it->onlywhenconnected && !ig) return false;
	if (ig && it->notsingle && sv.active && svs.maxclients > 1) return false;
	if (ig && it->notmulti && !(sv.active && svs.maxclients > 1)) return false;
	return true;
}

static int NextVisible (int from, int dir)
{
	int i, n = numitems;
	for (i = 1; i <= n; i++)
	{
		int k = ((from + dir * i) % n + n) % n;
		if (Visible (&items[k])) return k;
	}
	return from;
}

void ResMenu_Open (void)
{
	if (!loaded) return;
	resmenu_active = true;
	key_dest = key_menu;
	menu_open_time = realtime;
	if (!Visible (&items[sel])) sel = NextVisible (sel, 1);
}

static void Close (void)
{
	resmenu_active = false;
	key_dest = key_game;
}

void ResMenu_Draw (void)
{
	int i, y, count = 0, x = vid.width / 20;
	if (InGame ()) Draw_FadeScreen (); else Draw_Fill (0, 0, vid.width, vid.height, 0);
	for (i = 0; i < numitems; i++) if (Visible (&items[i])) count++;
	y = vid.height - 24 - count * 16;			/* CS 1.6 style: list sits at the bottom left */
	for (i = 0; i < numitems; i++)
	{
		char buf[64]; int k;
		if (!Visible (&items[i])) continue;
		for (k = 0; items[i].label[k] && k < 63; k++) /* bit 7 = Quake's alternate (gold) charset */ buf[k] = i == sel ? (char)(items[i].label[k] | 128) : items[i].label[k];
		buf[k] = 0;
		Draw_String (x, y, buf);
		y += 16;
	}
}

static void Activate (const char *cmd)
{
	if (!*cmd) return;
	if (!Q_strncasecmp (cmd, "engine ", 7)) { Cbuf_AddText ((char *)cmd + 7); Cbuf_AddText ("\n"); return; }
	if (!Q_strcasecmp (cmd, "ResumeGame")) { Close (); return; }
	if (!Q_strcasecmp (cmd, "Quit") || !Q_strcasecmp (cmd, "QuitNoConfirm") || !Q_strcasecmp (cmd, "QuitPrompt")) { Cbuf_AddText ("quit\n"); return; }
	if (!Q_strcasecmp (cmd, "Disconnect")) { Cbuf_AddText ("disconnect\n"); Close (); return; }
	/* Open...Dialog, OpenServerBrowser, ...: dialogs come from the other .res files; not wired yet */
	Con_Printf ("resmenu: command '%s' is not implemented yet\n", cmd);
}

void ResMenu_Key (int key)
{
	switch (key)
	{
	case K_ESCAPE:
		if (InGame ()) Close ();
		break;
	case K_UPARROW: sel = NextVisible (sel, -1); break;
	case K_DOWNARROW: sel = NextVisible (sel, 1); break;
	case K_ENTER: case K_MOUSE1: case K_AUX1:
		if (realtime - menu_open_time > 0.15f) Activate (items[sel].command);
		break;
	}
}

qboolean ResMenu_Loaded (void) { return loaded; }
