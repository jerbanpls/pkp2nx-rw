// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/peek.h>
#include <o2n/util.h>

/* "0x" and up to limit digits. The cursor stands behind them then. */
static bool read_hex(const char **cursor, unsigned limit, uint64_t *number)
{
    const char *s = *cursor;
    if (*s!='0' || (s[1]!='x' && s[1]!='X')) return false;
    const char *const digits = s += 2;
    uint64_t value = 0;
    for (unsigned digit; (digit = o2n_hex_digit(*s)) < 16; ++s) {
        if (s-digits == limit) return false;
        value = value<<4 | digit;
    }
    *cursor = s;
    *number = value;
    return s != digits;
}

/* One step of an expression: 1, or 0 at its end, or -1 for a bad one, which leaves *step. */
static int read_step(const char **cursor, O2nPeekStep *step)
{
    const char sign = **cursor;
    uint64_t distance = 0;
    if (sign!='>' && sign!='+' && sign!='-') return 0;
    ++*cursor;
    if (sign!='>' && !read_hex(cursor,8,&distance)) return -1;
    step->load = sign=='>';
    step->add = sign=='-' ? -(int64_t)distance : (int64_t)distance;
    return 1;
}

static bool expression(const char *line, O2nPeek *p, const char **begin, const char **end)
{
    const char *s = o2n_skip_blanks(line);
    *p = (O2nPeek){0};
    unsigned length = 0;
    while (*s!='+') {
        unsigned letter = (unsigned)((*s|32)-'a');
        if (letter >= 26 && (unsigned)(*s-'0') >= 10) return false;
        if (length+1 >= sizeof p->module) return false;
        p->module[length++] = *s++;
    }
    ++s;
    uint64_t value;
    if (!length || !read_hex(&s,8,&value) || value%4 || o2n_skip_blanks(s)==s) return false;
    p->offset = value;
    *begin = s = o2n_skip_blanks(s);
    if (*s=='s' && s[1]=='p') {
        p->reg = O2N_PEEK_REG_SP;
        s += 2;
    } else {
        if (*s!='x' || (unsigned)(s[1]-'0')>=10) return false;
        unsigned reg = s[1]-'0';
        s += 2;
        if ((unsigned)(*s-'0')<10) {
            if (!reg) return false;
            reg = 10*reg + (*s++-'0');
        }
        if (reg>30) return false;
        p->reg = reg;
    }
    O2nPeekStep step = {0};
    for (int more; (more = read_step(&s,&step)) != 0;) {
        if (p->nsteps == O2N_PEEK_STEPS) return false;
        p->step[p->nsteps++] = step;
        if (more < 0) return false;
    }
    *end = s;
    return true;
}

/* Nothing but blanks is left. */
static bool at_end(const char *s)
{
    return !*o2n_skip_blanks(s);
}

bool o2n_peek_parse(const char *value, O2nPeek *out)
{
    const char *from, *s;
    if (!expression(value,out,&from,&s) || *s!=':') return false;
    uint64_t size;
    ++s;
    if (!read_hex(&s,8,&size)) return false;
    const int length = (int)(s-from);
    if (!at_end(s)) return false;
    if (size%8 || size<8 || size>O2N_PEEK_FILE_MAX) return false;
    out->size = (uint32_t)size;
    o2n_snprintf(out->text,sizeof out->text,"%s+0x%x %.*s",out->module,out->offset,length,from);
    return true;
}

bool o2n_peek_parse_value(const char *value, O2nPeek *out)
{
    const char *from, *s;
    const bool good = expression(value,out,&from,&s) && at_end(s);
    if (good) o2n_snprintf(out->text,sizeof out->text,"%.*s",(int)(s-from),from);
    return good;
}

/* Reads a comparison; its number, or -1. */
static int read_comparison(const char **cursor)
{
    static const char signs[][3] = {
        [O2N_PEEK_OP_EQ]="==",[O2N_PEEK_OP_NE]="!=",[O2N_PEEK_OP_GE]=">=",[O2N_PEEK_OP_LT]="<",
    };
    for (unsigned op=0; op<O2N_ARRAY_SIZE(signs); ++op) {
        const size_t length = o2n_strlen(signs[op]);
        if (o2n_strncmp(*cursor,signs[op],length)) continue;
        *cursor += length;
        return (int)op;
    }
    return -1;
}

bool o2n_peek_parse_cond(const char *value, O2nPeekCond *out)
{
    const char *from, *s;
    if (!expression(value,&out->at,&from,&s)) return false;
    out->mask = UINT64_MAX;
    if (*s=='&' && (++s, !read_hex(&s,16,&out->mask))) return false;
    if (*s!=' ' && *s!='\t') return false;
    s = o2n_skip_blanks(s);
    const int op = read_comparison(&s);
    if (op < 0) return false;
    out->op = (uint8_t)op;
    s = o2n_skip_blanks(s);
    if (!read_hex(&s,16,&out->value) || !at_end(s)) return false;
    /* The whole condition as it was written, for the log. */
    o2n_snprintf(out->text,sizeof out->text,"%.*s",(int)(s-from),from);
    return true;
}

bool o2n_peek_eval(const O2nPeek *p, uint64_t value, O2nPeekRead read, void *ctx,
                   uint64_t *addr, uint32_t *failed_step)
{
    for (unsigned i=0; i<p->nsteps; ++i) {
        if (!p->step[i].load) value += p->step[i].add;
        else if (!read(ctx,value,&value)) {
            if (failed_step) *failed_step = i;
            return false;
        }
    }
    *addr = value;
    return true;
}

bool o2n_peek_cond_eval(const O2nPeekCond *c, uint64_t value, O2nPeekRead read, void *ctx,
                        bool *result)
{
    if (!o2n_peek_eval(&c->at,value,read,ctx,&value,NULL)) return false;
    value &= c->mask;
    switch (c->op) {
    case O2N_PEEK_OP_EQ: *result = value == c->value; break;
    case O2N_PEEK_OP_NE: *result = value != c->value; break;
    case O2N_PEEK_OP_GE: *result = value >= c->value; break;
    case O2N_PEEK_OP_LT: *result = value < c->value; break;
    default: return false;
    }
    return true;
}
