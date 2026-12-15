/* cs16q: KeyValues parser. See kv.h. */
#include <stdlib.h>
#include <string.h>
#include "kv.h"

#define KV_MAXDEPTH 32

typedef struct { const char *p, *end; kvdoc_t *d; const char *err; } kvp_t;

static int lc (int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int ieq (const char *a, const char *b)
{
	for (; *a && *b; a++, b++) if (lc ((unsigned char)*a) != lc ((unsigned char)*b)) return 0;
	return *a == *b;
}

/* token kinds: 0 end, 1 string, 2 '{', 3 '}' */
static int Tok (kvp_t *k, const char **s)
{
	for (;;)
	{
		while (k->p < k->end && (unsigned char)*k->p <= ' ') k->p++;
		if (k->p + 1 < k->end && k->p[0] == '/' && k->p[1] == '/') { while (k->p < k->end && *k->p != '\n') k->p++; continue; }
		break;
	}
	if (k->p >= k->end) return 0;
	if (*k->p == '{') { k->p++; return 2; }
	if (*k->p == '}') { k->p++; return 3; }
	{
		char *o = k->d->strings + k->d->strused;
		*s = o;
		if (*k->p == '"')
		{
			k->p++;
			while (k->p < k->end && *k->p != '"')
			{
				if (*k->p == '\\' && k->p + 1 < k->end)
				{
					k->p++;
					*o++ = *k->p == 'n' ? '\n' : *k->p == 't' ? '\t' : *k->p;
					k->p++;
				}
				else *o++ = *k->p++;
			}
			if (k->p < k->end) k->p++;       /* closing quote (an unterminated string just ends at EOF) */
		}
		else
		{
			while (k->p < k->end && (unsigned char)*k->p > ' ' && *k->p != '{' && *k->p != '}' && *k->p != '"') *o++ = *k->p++;
		}
		*o++ = 0;
		k->d->strused = (int)(o - k->d->strings);
		return 1;
	}
}

static int IsCond (const char *s) { return s[0] == '[' && s[1] == '$'; }

static kv_t *NewNode (kvp_t *k)
{
	if (k->d->used >= k->d->max) { k->err = "kv: node limit"; return NULL; }
	return &k->d->pool[k->d->used++];
}

static const char *Block (kvp_t *k, kv_t *parent, int depth)
{
	kv_t **tail = &parent->child;
	int t; const char *s;
	if (depth > KV_MAXDEPTH) return "kv: nested too deep";
	while ((t = Tok (k, &s)) != 0)
	{
		kv_t *n; const char *s2; int t2;
		if (t == 3) return depth ? NULL : "kv: unmatched }";
		if (t == 2) return "kv: { without a key";
		n = NewNode (k); if (!n) return k->err;
		n->key = s;
		t2 = Tok (k, &s2);
		if (t2 == 0) return "kv: key without a value";
		if (t2 == 3) return "kv: key without a value before }";
		if (t2 == 2)
		{
			const char *e = Block (k, n, depth + 1);
			if (e) return e;
			n->val = NULL;
		}
		else
		{
			n->val = s2;
			/* optional [$WIN32] style tag after a value: skip it (we keep every entry) */
			{
				const char *save = k->p; int sv = k->d->strused; const char *s3;
				if (Tok (k, &s3) == 1 && IsCond (s3)) ;
				else { k->p = save; k->d->strused = sv; }
			}
		}
		*tail = n; tail = &n->next;
	}
	return depth ? "kv: missing }" : NULL;
}

const char *KV_Parse (kvdoc_t *doc, const char *text, int len)
{
	kvp_t k; const char *e;
	memset (doc, 0, sizeof *doc);
	if (!text || len < 0) return "kv: no input";
	doc->max = len / 2 + 4;
	doc->pool = (kv_t *)calloc (doc->max, sizeof (kv_t));
	doc->strings = (char *)malloc (len * 2 + 16);
	if (!doc->pool || !doc->strings) { KV_Free (doc); return "kv: out of memory"; }
	doc->root = &doc->pool[doc->used++];
	k.p = text; k.end = text + len; k.d = doc; k.err = NULL;
	e = Block (&k, doc->root, 0);
	if (e) { KV_Free (doc); return e; }
	return NULL;
}

void KV_Free (kvdoc_t *doc) { free (doc->pool); free (doc->strings); memset (doc, 0, sizeof *doc); }

const kv_t *KV_Child (const kv_t *n, const char *key)
{
	const kv_t *c;
	if (!n) return NULL;
	for (c = n->child; c; c = c->next) if (ieq (c->key, key)) return c;
	return NULL;
}
const char *KV_Str (const kv_t *n, const char *key, const char *def)
{
	const kv_t *c = KV_Child (n, key);
	return (c && c->val) ? c->val : def;
}
int KV_Int (const kv_t *n, const char *key, int def)
{
	const char *s = KV_Str (n, key, NULL);
	return s ? atoi (s) : def;
}

char *KV_ToUtf8 (const unsigned char *d, int len, int *outlen)
{
	char *o; int i, n = 0;
	if (len >= 2 && d[0] == 0xFF && d[1] == 0xFE)
	{
		o = (char *)malloc (len * 2 + 4);
		if (!o) return NULL;
		for (i = 2; i + 1 < len; i += 2)
		{
			unsigned c = d[i] | (d[i + 1] << 8);
			if (c >= 0xD800 && c < 0xE000) { o[n++] = '?'; if (c < 0xDC00) i += 2; }   /* surrogate pair */
			else if (c < 0x80) o[n++] = (char)c;
			else if (c < 0x800) { o[n++] = (char)(0xC0 | (c >> 6)); o[n++] = (char)(0x80 | (c & 63)); }
			else { o[n++] = (char)(0xE0 | (c >> 12)); o[n++] = (char)(0x80 | ((c >> 6) & 63)); o[n++] = (char)(0x80 | (c & 63)); }
		}
	}
	else
	{
		int skip = (len >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF) ? 3 : 0;
		o = (char *)malloc (len + 4);
		if (!o) return NULL;
		memcpy (o, d + skip, len - skip); n = len - skip;
	}
	o[n] = 0; if (outlen) *outlen = n;
	return o;
}
