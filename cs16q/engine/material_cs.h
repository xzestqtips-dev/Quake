/*
 * material_cs.h - surface materials for bullet penetration, GoldSrc style.
 *
 * GoldSrc finds a surface's material from its texture name through sound/materials.txt:
 *     // comment
 *     C CEIL1_1
 *     M METAL1_1
 * (first character is the material, then the texture name, case-insensitive). The engine skips the animation
 * prefix "-0"/"+0" and a leading '{' '!' '~' or ' ' before the lookup and compares the first 12 characters.
 * A texture that is not listed is concrete.
 *
 * Without a materials.txt (Quake test maps) Mat_Find falls back to a few name keywords, so different textures
 * still behave differently while testing. A loaded file always wins.
 *
 * Penetration values are the stock CS 1.6 ones as written from the published numbers (ReGameDLL_CS FireBullets3,
 * wpn_shared); check them against regamedll before release, like the rest of the weapon table.
 *
 * No engine dependencies.
 */
#ifndef MATERIAL_CS_H
#define MATERIAL_CS_H

#define MAT_CONCRETE 'C'
#define MAT_METAL    'M'
#define MAT_DIRT     'D'
#define MAT_VENT     'V'
#define MAT_GRATE    'G'
#define MAT_TILE     'T'
#define MAT_SLOSH    'S'
#define MAT_WOOD     'W'
#define MAT_COMPUTER 'P'
#define MAT_GLASS    'Y'
#define MAT_FLESH    'F'

#define MAT_MAXENTRIES 1024

/* forget every loaded entry */
void Mat_Clear(void);
/* parses the text of a materials.txt (NUL terminated), adding to the table. Returns the number of entries added.
 * Bad lines are skipped. The text is copied, the caller may free it. */
int  Mat_Load(const char *text);
/* number of loaded entries */
int  Mat_Count(void);
/* material character for a texture name; MAT_CONCRETE if unknown */
char Mat_Find(const char *texname);
/* how a bullet is affected passing through `mat`: `powscale` multiplies the ammo's penetration power (the thickest
 * wall it can cross), `dmgmod` multiplies the bullet's remaining damage after crossing. */
void Mat_Params(char mat, float *powscale, float *dmgmod);

#endif
