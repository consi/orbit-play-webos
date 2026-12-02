// SPDX-License-Identifier: AGPL-3.0-only
#include "core/json.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
	const char *p, *end;
	int depth;
} Parser;

static void skip_ws(Parser *ps)
{
	while(ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r'))
		ps->p++;
}

static JVal *new_val(JType t)
{
	JVal *v = calloc(1, sizeof(JVal));
	if(v)
		v->type = t;
	return v;
}

static void put_utf8(SBuf *sb, unsigned cp)
{
	if(cp < 0x80)
		sb_putc(sb, (char)cp);
	else if(cp < 0x800)
	{
		sb_putc(sb, (char)(0xC0 | (cp >> 6)));
		sb_putc(sb, (char)(0x80 | (cp & 0x3F)));
	}
	else if(cp < 0x10000)
	{
		sb_putc(sb, (char)(0xE0 | (cp >> 12)));
		sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));
		sb_putc(sb, (char)(0x80 | (cp & 0x3F)));
	}
	else
	{
		sb_putc(sb, (char)(0xF0 | (cp >> 18)));
		sb_putc(sb, (char)(0x80 | ((cp >> 12) & 0x3F)));
		sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));
		sb_putc(sb, (char)(0x80 | (cp & 0x3F)));
	}
}

static int hex4(const char *p, unsigned *out)
{
	unsigned v = 0;
	for(int i = 0; i < 4; i++)
	{
		char c = p[i];
		v <<= 4;
		if(c >= '0' && c <= '9') v |= (unsigned)(c - '0');
		else if(c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
		else if(c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
		else return 0;
	}
	*out = v;
	return 1;
}

static char *parse_string(Parser *ps)
{
	if(ps->p >= ps->end || *ps->p != '"')
		return NULL;
	ps->p++;
	SBuf sb;
	sb_init(&sb);
	while(ps->p < ps->end && *ps->p != '"')
	{
		char c = *ps->p++;
		if((unsigned char)c < 0x20)
			goto fail;
		if(c != '\\')
		{
			sb_putc(&sb, c);
			continue;
		}
		if(ps->p >= ps->end)
			goto fail;
		c = *ps->p++;
		switch(c)
		{
			case '"': sb_putc(&sb, '"'); break;
			case '\\': sb_putc(&sb, '\\'); break;
			case '/': sb_putc(&sb, '/'); break;
			case 'b': sb_putc(&sb, '\b'); break;
			case 'f': sb_putc(&sb, '\f'); break;
			case 'n': sb_putc(&sb, '\n'); break;
			case 'r': sb_putc(&sb, '\r'); break;
			case 't': sb_putc(&sb, '\t'); break;
			case 'u':
			{
				unsigned cp;
				if(ps->end - ps->p < 4 || !hex4(ps->p, &cp))
					goto fail;
				ps->p += 4;
				if(cp >= 0xD800 && cp <= 0xDBFF && ps->end - ps->p >= 6 && ps->p[0] == '\\' && ps->p[1] == 'u')
				{
					unsigned lo;
					if(hex4(ps->p + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF)
					{
						cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
						ps->p += 6;
					}
				}
				put_utf8(&sb, cp);
				break;
			}
			default: goto fail;
		}
	}
	if(ps->p >= ps->end)
		goto fail;
	ps->p++;
	if(!sb.buf)
		sb_putc(&sb, 0), sb.len = 0;
	return sb.buf;
fail:
	sb_free(&sb);
	return NULL;
}

static JVal *parse_value(Parser *ps);

static JVal *parse_container(Parser *ps, bool object)
{
	if(++ps->depth > 32)
		return NULL;
	ps->p++;
	JVal *v = new_val(object ? J_OBJ : J_ARR);
	if(!v)
		return NULL;
	JVal **tail = &v->child;
	skip_ws(ps);
	if(ps->p < ps->end && *ps->p == (object ? '}' : ']'))
	{
		ps->p++;
		ps->depth--;
		return v;
	}
	for(;;)
	{
		char *key = NULL;
		skip_ws(ps);
		if(object)
		{
			key = parse_string(ps);
			if(!key)
				goto fail;
			skip_ws(ps);
			if(ps->p >= ps->end || *ps->p != ':')
			{
				free(key);
				goto fail;
			}
			ps->p++;
		}
		JVal *item = parse_value(ps);
		if(!item)
		{
			free(key);
			goto fail;
		}
		item->key = key;
		*tail = item;
		tail = &item->next;
		skip_ws(ps);
		if(ps->p >= ps->end)
			goto fail;
		if(*ps->p == ',')
		{
			ps->p++;
			continue;
		}
		if(*ps->p == (object ? '}' : ']'))
		{
			ps->p++;
			break;
		}
		goto fail;
	}
	ps->depth--;
	return v;
fail:
	json_free(v);
	return NULL;
}

static JVal *parse_value(Parser *ps)
{
	skip_ws(ps);
	if(ps->p >= ps->end)
		return NULL;
	char c = *ps->p;
	if(c == '{' || c == '[')
		return parse_container(ps, c == '{');
	if(c == '"')
	{
		char *s = parse_string(ps);
		if(!s)
			return NULL;
		JVal *v = new_val(J_STR);
		if(!v)
		{
			free(s);
			return NULL;
		}
		v->s = s;
		return v;
	}
	if(ps->end - ps->p >= 4 && !strncmp(ps->p, "true", 4))
	{
		ps->p += 4;
		JVal *v = new_val(J_BOOL);
		if(v) v->b = true;
		return v;
	}
	if(ps->end - ps->p >= 5 && !strncmp(ps->p, "false", 5))
	{
		ps->p += 5;
		return new_val(J_BOOL);
	}
	if(ps->end - ps->p >= 4 && !strncmp(ps->p, "null", 4))
	{
		ps->p += 4;
		return new_val(J_NULL);
	}
	if(c == '-' || (c >= '0' && c <= '9'))
	{
		char num[64];
		size_t n = 0;
		while(ps->p < ps->end && n < sizeof(num) - 1 && strchr("+-0123456789.eE", *ps->p))
			num[n++] = *ps->p++;
		num[n] = 0;
		char *endp;
		double d = strtod(num, &endp);
		if(endp != num + n) // the whole token must be a number
			return NULL;
		JVal *v = new_val(J_NUM);
		if(v) v->n = d;
		return v;
	}
	return NULL;
}

JVal *json_parse(const char *text, size_t len)
{
	if(!text)
		return NULL;
	Parser ps = { text, text + len, 0 };
	JVal *v = parse_value(&ps);
	if(!v)
		return NULL;
	skip_ws(&ps);
	if(ps.p != ps.end)
	{
		json_free(v);
		return NULL;
	}
	return v;
}

void json_free(JVal *v)
{
	while(v)
	{
		JVal *next = v->next;
		json_free(v->child);
		free(v->s);
		free(v->key);
		free(v);
		v = next;
	}
}

JVal *json_get(const JVal *obj, const char *key)
{
	if(!obj || obj->type != J_OBJ)
		return NULL;
	JVal *found = NULL;
	for(JVal *m = obj->child; m; m = m->next)
		if(m->key && !strcmp(m->key, key))
			found = m; // last one wins, like Python's json
	return found;
}

const char *json_str(const JVal *obj, const char *key)
{
	JVal *v = json_get(obj, key);
	return v && v->type == J_STR ? v->s : NULL;
}

bool json_bool(const JVal *obj, const char *key, bool *out)
{
	JVal *v = json_get(obj, key);
	if(!v || v->type != J_BOOL)
		return false;
	*out = v->b;
	return true;
}

bool json_int(const JVal *obj, const char *key, long long *out)
{
	JVal *v = json_get(obj, key);
	if(!v || v->type != J_NUM || v->n != (double)(long long)v->n)
		return false;
	*out = (long long)v->n;
	return true;
}

bool json_is_true(const JVal *obj, const char *key)
{
	bool b = false;
	return json_bool(obj, key, &b) && b;
}

void sb_init(SBuf *sb) { memset(sb, 0, sizeof(*sb)); }

void sb_free(SBuf *sb)
{
	free(sb->buf);
	sb_init(sb);
}

static void sb_reserve(SBuf *sb, size_t extra)
{
	if(sb->len + extra + 1 <= sb->cap)
		return;
	size_t cap = sb->cap ? sb->cap * 2 : 128;
	while(cap < sb->len + extra + 1)
		cap *= 2;
	char *b = realloc(sb->buf, cap);
	if(!b)
		abort();
	sb->buf = b;
	sb->cap = cap;
}

void sb_putc(SBuf *sb, char c)
{
	sb_reserve(sb, 1);
	sb->buf[sb->len++] = c;
	sb->buf[sb->len] = 0;
}

void sb_puts(SBuf *sb, const char *s)
{
	size_t n = strlen(s);
	sb_reserve(sb, n);
	memcpy(sb->buf + sb->len, s, n + 1);
	sb->len += n;
}

void sb_printf(SBuf *sb, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if(n <= 0)
		return;
	sb_reserve(sb, (size_t)n);
	va_start(ap, fmt);
	vsnprintf(sb->buf + sb->len, (size_t)n + 1, fmt, ap);
	va_end(ap);
	sb->len += (size_t)n;
}

void sb_json_str(SBuf *sb, const char *s)
{
	sb_putc(sb, '"');
	for(; s && *s; s++)
	{
		unsigned char c = (unsigned char)*s;
		if(c == '"' || c == '\\')
		{
			sb_putc(sb, '\\');
			sb_putc(sb, (char)c);
		}
		else if(c < 0x20)
			sb_printf(sb, "\\u%04x", c);
		else
			sb_putc(sb, (char)c);
	}
	sb_putc(sb, '"');
}
