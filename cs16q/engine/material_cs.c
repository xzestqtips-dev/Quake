/* material_cs.c - see material_cs.h */
#include <string.h>
#include <ctype.h>
#include "material_cs.h"

#define NAMEMAX 12      /* GoldSrc compares the first 12 characters of a texture name */

typedef struct { char name[NAMEMAX + 1]; char mat; } mat_entry_t;

static mat_entry_t entries[MAT_MAXENTRIES];
static int         count;

void Mat_Clear(void)
{
	count = 0;
}

int Mat_Count(void)
{
	return count;
}

static const char *skip_prefix(const char *n)
{
	if (n[0] == '-' || n[0] == '+')
	{
		if (!n[1])
			return n + 1;
		n += 2;
	}
	if (*n == '{' || *n == '!' || *n == '~' || *n == ' ')
		n++;
	return n;
}

static int name_eq(const char *a, const char *b)
{
	int i;
	for (i = 0; i < NAMEMAX; i++)
	{
		int ca = toupper((unsigned char)a[i]), cb = toupper((unsigned char)b[i]);
		if (ca != cb)
			return 0;
		if (!ca)
			return 1;
	}
	return 1;
}

int Mat_Load(const char *text)
{
	int added = 0;
	const char *p = text;

	if (!text)
		return 0;
	while (*p)
	{
		const char *line = p, *end;
		char mat;
		char name[NAMEMAX + 1];
		int n = 0;

		while (*p && *p != '\n')
			p++;
		end = p;
		if (*p == '\n')
			p++;

		while (line < end && (*line == ' ' || *line == '\t' || *line == '\r'))
			line++;
		if (line >= end || (line[0] == '/' && line + 1 < end && line[1] == '/'))
			continue;
		mat = (char)toupper((unsigned char)*line++);
		if (!isalpha((unsigned char)mat) || line >= end || (*line != ' ' && *line != '\t'))
			continue;
		while (line < end && (*line == ' ' || *line == '\t'))
			line++;
		while (line < end && !isspace((unsigned char)*line) && n < NAMEMAX)
			name[n++] = *line++;
		name[n] = 0;
		if (!n || count >= MAT_MAXENTRIES)
			continue;
		memcpy(entries[count].name, name, n + 1);
		entries[count].mat = mat;
		count++;
		added++;
	}
	return added;
}

static int has_word(const char *name, const char *word)
{
	int i, wl = (int)strlen(word);
	for (i = 0; name[i]; i++)
	{
		int j;
		for (j = 0; j < wl && name[i + j] && toupper((unsigned char)name[i + j]) == word[j]; j++)
			;
		if (j == wl)
			return 1;
	}
	return 0;
}

char Mat_Find(const char *texname)
{
	int i;
	const char *n;

	if (!texname || !texname[0])
		return MAT_CONCRETE;
	n = skip_prefix(texname);
	for (i = count - 1; i >= 0; i--)        /* later lines override earlier ones */
		if (name_eq(entries[i].name, n))
			return entries[i].mat;
	if (count > 0)
		return MAT_CONCRETE;                /* a materials.txt is loaded: unlisted means concrete */
	/* no file: keyword fallback for test maps */
	if (has_word(n, "METAL") || has_word(n, "WIZMET") || has_word(n, "IRON"))  return MAT_METAL;
	if (has_word(n, "WOOD") || has_word(n, "PLANK") || has_word(n, "CRATE"))   return MAT_WOOD;
	if (has_word(n, "GLASS"))                                                  return MAT_GLASS;
	if (has_word(n, "TILE"))                                                   return MAT_TILE;
	if (has_word(n, "GRATE") || has_word(n, "FENCE"))                          return MAT_GRATE;
	if (has_word(n, "VENT"))                                                   return MAT_VENT;
	if (has_word(n, "COMP") || has_word(n, "SCREEN"))                          return MAT_COMPUTER;
	if (has_word(n, "DIRT") || has_word(n, "SAND") || has_word(n, "GRASS"))    return MAT_DIRT;
	return MAT_CONCRETE;
}

void Mat_Params(char mat, float *powscale, float *dmgmod)
{
	float ps = 1.0f, dm = 0.5f;     /* stock default: full power, half damage */

	switch (mat)
	{
	case MAT_METAL:    ps = 0.15f; dm = 0.2f;  break;
	case MAT_CONCRETE: ps = 0.25f;             break;
	case MAT_GRATE:    ps = 0.5f;  dm = 0.4f;  break;
	case MAT_VENT:     ps = 0.5f;  dm = 0.45f; break;
	case MAT_TILE:     ps = 0.65f; dm = 0.3f;  break;
	case MAT_COMPUTER: ps = 0.4f;  dm = 0.45f; break;
	case MAT_WOOD:     ps = 1.0f;  dm = 0.6f;  break;
	default: break;
	}
	*powscale = ps;
	*dmgmod = dm;
}
