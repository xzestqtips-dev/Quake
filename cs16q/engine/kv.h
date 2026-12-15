/* cs16q: Valve KeyValues text parser (.res menu files, cstrike_english.txt, liblist-style files).
 * No engine dependencies. "//" comments, quoted/unquoted tokens, nested { } blocks, [$CONDITIONAL] tags skipped. */
#ifndef CS16Q_KV_H
#define CS16Q_KV_H

typedef struct kv_s { const char *key, *val; struct kv_s *child, *next; } kv_t;   /* val is NULL for a block */
typedef struct { kv_t *root; kv_t *pool; int used, max; char *strings; int strused; } kvdoc_t;

/* NULL on success; doc->root is a pseudo node whose children are the top-level entries. */
const char *KV_Parse (kvdoc_t *doc, const char *text, int len);
void KV_Free (kvdoc_t *doc);

const kv_t *KV_Child (const kv_t *n, const char *key);             /* first child, case-insensitive; NULL if none */
const char *KV_Str (const kv_t *n, const char *key, const char *def);
int KV_Int (const kv_t *n, const char *key, int def);

/* Decode a UTF-16LE (BOM FFFE) file to UTF-8 in a new malloc'd NUL-terminated buffer; plain input is copied. Free with free(). */
char *KV_ToUtf8 (const unsigned char *data, int len, int *outlen);

#endif
