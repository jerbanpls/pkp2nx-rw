// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/peek.h>
#include <o2n/util.h>

static const char *skip_space(const char *s)
{
    while (*s==' ' || *s=='\t') ++s;
    return s;
}

static bool read_hex(const char **cursor, unsigned limit, uint64_t *number)
{
    const char *s = *cursor;
    if (*s!='0' || (s[1]!='x' && s[1]!='X')) return false;
    s += 2;
    uint64_t value = 0;
    unsigned n = 0;
    for (;;) {
        unsigned digit = (unsigned)(*s-'0');
        if (digit > 9) {
            unsigned letter = (unsigned)((*s|32)-'a');
            if (letter >= 6) break;
            digit = letter+10;
        }
        if (++n > limit) return false;
        value = (value<<4) | digit;
        ++s;
    }
    *cursor = s;
    *number = value;
    return n != 0;
}

static bool expression(const char *line, O2nPeek *p, const char **begin, const char **end)
{
    const char *s = skip_space(line);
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
    if (!length || !read_hex(&s,8,&value) || value%4 || skip_space(s)==s) return false;
    p->offset = value;
    *begin = s = skip_space(s);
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
    while (*s=='>' || *s=='+' || *s=='-') {
        if (p->nsteps >= O2N_PEEK_STEPS) return false;
        O2nPeekStep *step = p->step+p->nsteps++;
        char op = *s++;
        if (op=='>') step->load = true;
        else {
            if (!read_hex(&s,8,&value)) return false;
            step->add = op=='-' ? -(int64_t)value : (int64_t)value;
        }
    }
    *end = s;
    return true;
}

bool o2n_peek_parse(const char *value, O2nPeek *out)
{
    const char *first, *s;
    uint64_t size;
    if (!expression(value,out,&first,&s) || *s++!=':' || !read_hex(&s,8,&size) ||
        *skip_space(s) || !size || size%8 || size>O2N_PEEK_FILE_MAX) return false;
    out->size = size;
    o2n_snprintf(out->text,sizeof out->text,"%s+0x%x %.*s",out->module,out->offset,
                 (int)(s-first),first);
    return true;
}

bool o2n_peek_parse_value(const char *value, O2nPeek *out)
{
    const char *first, *s;
    if (!expression(value,out,&first,&s) || *skip_space(s)) return false;
    o2n_snprintf(out->text,sizeof out->text,"%.*s",(int)(s-first),first);
    return true;
}

bool o2n_peek_parse_cond(const char *value, O2nPeekCond *out)
{
    const char *first, *s;
    if (!expression(value,&out->at,&first,&s)) return false;
    out->mask = UINT64_MAX;
    if (*s=='&') {
        ++s;
        if (!read_hex(&s,16,&out->mask)) return false;
    }
    if (skip_space(s)==s) return false;
    s = skip_space(s);
    char op = *s++;
    if (op=='<') out->op = O2N_PEEK_OP_LT;
    else {
        if (!op || *s++!='=') return false;
        if (op=='!') out->op = O2N_PEEK_OP_NE;
        else if (op=='=') out->op = O2N_PEEK_OP_EQ;
        else if (op=='>') out->op = O2N_PEEK_OP_GE;
        else return false;
    }
    s = skip_space(s);
    if (!read_hex(&s,16,&out->value) || *skip_space(s)) return false;
    o2n_snprintf(out->text,sizeof out->text,"%.*s",(int)(s-first),first);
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
