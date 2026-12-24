#!/usr/bin/env python3
"""prismmigrate — переносит программы Prismflow 0.19.x на синтаксис 0.20.

  python3 prismmigrate.py file.pr [...]      # переписать файлы на месте (копия остаётся в file.pr.bak)
  python3 prismmigrate.py -o out.pr in.pr    # результат в другой файл
  python3 prismmigrate.py --stdout in.pr     # вывести результат

Что меняется: имена методов и функций (keep, fold, pos, ...), len(x) и x.len -> #x, `a in b` -> `b has a`,
print/write -> putln/put, тройные кавычки -> строка с \\n, to_int/to_float/... -> int/float/..., infix where/select -> .keep/.map.
Места, которые нельзя перенести надёжно (remove/rem по типу значения, count(f), write с несколькими аргументами,
repeat), остаются как есть, а скрипт пишет предупреждение «MANUAL» в stderr.
"""
import re, sys, os

METHODS = {
    'filter': 'keep', 'wh': 'keep', 'where': 'keep', 'whr': 'keep', 'select': 'map', 'sel': 'map',
    'flat_map': 'fmap', 'partition': 'part', 'reduce': 'fold', 'contains': 'has', 'index_of': 'pos', 'idx': 'pos',
    'last_index_of': 'rpos', 'last_idx': 'rpos', 'reverse': 'rev', 'unique': 'uniq', 'enumerate': 'enum', 'chunk': 'chunks',
    'window': 'windows', 'sliding': 'windows', 'group_by': 'by', 'group': 'by', 'to_list': 'list', 'to_obj': 'obj', 'insert': 'ins',
    'pad_left': 'padl', 'pad_right': 'padr', 'capitalize': 'cap', 'split_once': 'cut', 'starts_with': 'starts',
    'ends_with': 'ends', 'strip_prefix': 'unpref', 'strip_suffix': 'unsuf', 'matches_re': 're_full', 'contains_re': 're_has',
    'find_re': 're_find', 'find_all_re': 're_all', 'replace_re': 're_sub', 'split_re': 're_split', 'remove_value': 'discard',
    'rem_val': 'discard', 'dcopy': 'deepcopy', 'catch_error': 'on_error', 'min_by': 'min', 'max_by': 'max', 'to_int': 'int',
    'to_float': 'float', 'to_string': 'str', 'to_number': 'num', 'repl': 'replace', 'cat': 'concat', 'json': 'unjson', 'print': 'putln', 'product': 'cross', 'combinations': 'pick', 'permutations': 'ords', 'comb': 'binom',
}
FUNCS = {'print': 'putln', 'write': 'put', 'comb': 'binom', 'json_str': 'json', 'permutations': 'ords', 'combinations': 'pick',
         'product': 'cross', 'cat': 'concat', 'bisect_left': 'slot', 'bisect_right': 'slot_after'}
FUNC_AS_METHOD = set(METHODS) - {'json', 'cat', 'remove_value', 'print'}  # rev(xs), uniq(xs) и т. п. в виде функции
MANUAL_METHODS_UNUSED = {'remove': 'arrays use pop(i), strings del(i), objects keep remove(key)', 'rem': 'arrays pop(i), strings del(i), objects remove(key)',
                  'repeat': 'use s * n or xs * n'}
IDRE = re.compile(r'[A-Za-z_\u0400-\u04FF][A-Za-z_0-9\u0400-\u04FF]*')
NUMRE = re.compile(r'\d[\d_]*(\.\d+)?([eE][+-]?\d+)?d?')
OPS = ['...', '**', '==', '!=', '<=', '>=', '->', '::', ':=', '+=', '-=', '*=', '/=', '..', '?.', '??', '<<', '>>']
INFIX = ('where', 'select', 'wh', 'sel', 'whr')
KW = {'and', 'or', 'not', 'is', 'in', 'else', 'match', 'when', 'return', 'as', 'await', 'next', 'stop', 'true', 'false', 'none'}
CMP = {'==', '!=', '<', '>', '<=', '>=', 'is', 'in'}
STOP_L = CMP | {'and', 'or', 'not', '??', ',', '=', ':=', '+=', '-=', '*=', '/=', '->', 'when', 'return', ';', '\n', 'match', 'else', '::', ':', '?'}


class Tok:
    __slots__ = ('t', 's')

    def __init__(self, t, s): self.t = t; self.s = s

    def __repr__(self): return '%s:%r' % (self.t, self.s)


def warn(msg):
    sys.stderr.write('MANUAL: ' + msg + '\n')


def lex(src):
    out = []; i = 0; n = len(src)
    while i < n:
        c = src[i]
        if c == '\n': out.append(Tok('nl', c)); i += 1; continue
        if c in ' \t\r': j = i
        if c in ' \t\r':
            while j < n and src[j] in ' \t\r': j += 1
            out.append(Tok('ws', src[i:j])); i = j; continue
        if src.startswith('//', i):
            j = src.find('\n', i); j = n if j < 0 else j
            out.append(Tok('comment', src[i:j])); i = j; continue
        if src.startswith('"""', i):
            j = src.find('"""', i + 3); j = n if j < 0 else j + 3
            out.append(Tok('triple', src[i:j])); i = j; continue
        if c in '"\'`':
            j = i + 1
            while j < n and src[j] != c and src[j] != '\n':
                j += 2 if src[j] == '\\' else 1
            j = min(j + 1, n)
            out.append(Tok('bq' if c == '`' else 'str', src[i:j])); i = j; continue
        m = IDRE.match(src, i)
        if m: out.append(Tok('kw' if m.group() in KW else 'id', m.group())); i = m.end(); continue
        if c.isdigit():
            m = NUMRE.match(src, i)
            if src.startswith('..', m.end() - 1) and m.group().endswith('.'): pass
            out.append(Tok('num', m.group())); i = m.end(); continue
        for op in OPS:
            if src.startswith(op, i): out.append(Tok('op', op)); i += len(op); break
        else:
            out.append(Tok('op', c)); i += 1
    return out


def sig(toks, i, step):
    """ближайший не-пробельный токен от i в направлении step (индекс или -1/len)"""
    i += step
    while 0 <= i < len(toks) and toks[i].t in ('ws', 'comment'): i += step
    return i


def match_close(toks, i):
    d = 0
    for j in range(i, len(toks)):
        if toks[j].t == 'op':
            if toks[j].s in '([{': d += 1
            elif toks[j].s in ')]}':
                d -= 1
                if d == 0: return j
    return -1


def match_open(toks, i):
    d = 0
    for j in range(i, -1, -1):
        if toks[j].t == 'op':
            if toks[j].s in ')]}': d += 1
            elif toks[j].s in '([{':
                d -= 1
                if d == 0: return j
    return -1


def text(toks): return ''.join(t.s for t in toks)


def chain_start(toks, i):
    """i — индекс последнего токена цепочки; возвращает индекс первого токена primary"""
    j = i
    while True:
        t = toks[j]
        if t.t == 'op' and t.s in ')]':
            o = match_open(toks, j)
            if o < 0: return j
            j = o
            p = sig(toks, j, -1)
            if p >= 0 and (toks[p].t == 'id' or (toks[p].t == 'op' and toks[p].s in ')]')) and toks[j].s in '([' and toks[j - 1].t != 'ws':
                j = p; continue
            if p >= 0 and toks[p].t in ('id', 'num', 'str', 'bq') and toks[j].s == '[' and toks[j - 1].t != 'ws':
                j = p; continue
            # группа (...) как primary
            q = sig(toks, j, -1)
            if q >= 0 and toks[q].t == 'op' and toks[q].s in ('.', '?.'):
                j = sig(toks, q, -1); continue
            return j
        if t.t in ('id', 'num', 'str', 'bq', 'kw'):
            p = sig(toks, j, -1)
            if p >= 0 and toks[p].t == 'op' and toks[p].s in ('.', '?.'):
                k = sig(toks, p, -1)
                if k < 0: return j
                j = k; continue
            return j
        return j


def is_chain(toks):
    """строка токенов — один primary с постфиксами (без операторов верхнего уровня)"""
    d = 0; prev = None
    for t in toks:
        if t.t in ('ws', 'comment'): continue
        if t.t == 'op':
            if t.s in '([{': d += 1; prev = t; continue
            if t.s in ')]}': d -= 1; prev = t; continue
            if d == 0 and t.s not in ('.', '?.'): return False
        elif d == 0 and t.t == 'kw' and t.s not in ('true', 'false', 'none'): return False
        elif d == 0 and prev is not None and prev.t in ('id', 'num', 'str', 'bq') and t.t in ('id', 'num', 'str', 'bq'): return False
        prev = t
    return True


def mig_bq(s):
    """обратные кавычки: переносим код внутри {…}"""
    out = []; i = 0; n = len(s)
    while i < n:
        c = s[i]
        if c == '\\': out.append(s[i:i + 2]); i += 2; continue
        if c == '{':
            d = 0; j = i
            while j < n:
                if s[j] == '{': d += 1
                elif s[j] == '}':
                    d -= 1
                    if d == 0: break
                j += 1
            out.append('{' + migrate_expr(s[i + 1:j]) + '}'); i = j + 1; continue
        out.append(c); i += 1
    return ''.join(out)


def triple_to_str(s):
    body = s[3:-3] if s.endswith('"""') else s[3:]
    if body.startswith('\n'): body = body[1:]
    body = body.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n')
    return '"' + body + '"'


def migrate_expr(src):
    return text(migrate_tokens(lex(src)))


def scan_names(toks):
    """Имена, которые программа определяет сама (функции, переменные, параметры), и ключи объектов —
    их нельзя переименовывать: иначе `product xs = …` и `user.count` молча сменили бы смысл."""
    lines = [[]]
    for t in toks:
        if t.t == 'nl': lines.append([])
        elif t.t not in ('ws', 'comment'): lines[-1].append(t)
        elif t.t == 'ws' and lines[-1]: pass
    defs = set(); keys = set(); funs = set()
    for ln in lines:
        d = 0; eq = -1
        for k, x in enumerate(ln):
            if x.t == 'op':
                if x.s in '([{': d += 1
                elif x.s in ')]}': d -= 1
                elif d == 0 and x.s in ('=', ':=') and eq < 0: eq = k
                elif d > 0 and x.s == ':' and k > 0 and ln[k - 1].t in ('id', 'str') and (k < 2 or ln[k - 2].s in ('[', ',', '{')):
                    keys.add(ln[k - 1].s.strip('"\''))
        if ln and ln[0].t == 'id':
            head = ln[:eq] if eq >= 0 else []
            # name = …, name a b = …, name(a, b) = …, name(a): …, a, b := …
            if head and (len(head) == 1 or head[1].s in ('(', ',', '[') or head[1].t in ('id', 'num', 'str')):
                for x in head:
                    if x.t == 'id': defs.add(x.s)
            if eq < 0 and len(ln) > 2 and ln[1].s == '(' and ln[-1].s == ':': defs.add(ln[0].s); funs.add(ln[0].s)
            # функция: есть параметры перед `=` — значит её могут вызывать и как метод
            if len(head) > 1 and head[1].s != ',' : funs.add(ln[0].s)
        for k, x in enumerate(ln):
            if x.t == 'op' and x.s == '->' and k > 0:
                if ln[k - 1].t == 'id' and (k < 2 or ln[k - 2].s in ('(', ',', '=')): defs.add(ln[k - 1].s)
                elif ln[k - 1].s == ')':
                    j = k - 2; ps = []
                    while j >= 0 and (ln[j].t == 'id' or ln[j].s == ','):
                        if ln[j].t == 'id': ps.append(ln[j].s)
                        j -= 1
                    if j >= 0 and ln[j].s == '(' and (j == 0 or ln[j - 1].t != 'id'): defs.update(ps)
            if x.s in ('.', '?.') and k + 2 < len(ln) and ln[k + 1].t == 'id' and ln[k + 2].s in (':=', '='): keys.add(ln[k + 1].s)
    return defs, keys, funs


DEFS = set(); KEYS = set(); FUNS = set()


def migrate_tokens(toks):
    toks = [Tok(t.t, t.s) for t in toks]
    # 1. строки
    for t in toks:
        if t.t == 'triple': t.s = triple_to_str(t.s); t.t = 'str'
        elif t.t == 'bq': t.s = '`' + mig_bq(t.s[1:-1]) + ('`' if t.s.endswith('`') and len(t.s) > 1 else '')
    # 5. имена
    n = len(toks)
    while True:
      changed_names = False
      for i, t in enumerate(toks):
        if t.t != 'id': continue
        p = sig(toks, i, -1); nx = sig(toks, i, 1)
        after_dot = p >= 0 and toks[p].t == 'op' and toks[p].s in ('.', '?.')
        call = nx < n and toks[nx].t == 'op' and toks[nx].s == '(' and toks[nx - 1].t != 'ws'
        if after_dot:
            q = sig(toks, p, -1)
            ns = q >= 0 and toks[q].t == 'id' and toks[q].s in ('http', 'file')
            if t.s in METHODS and not (ns and t.s in ('json', 'print', 'cat')):
                if t.s in KEYS or t.s in FUNS:
                    if METHODS[t.s] != t.s: warn('.%s kept: the program has its own field or function with this name' % t.s)
                elif call:
                    t.s = METHODS[t.s]
                else:
                    warn('.%s without parentheses left as is (object field, or a method reference: write _.%s)' % (t.s, METHODS[t.s]))
        else:
            if t.s in DEFS:
                pass
            elif t.s in FUNCS and (call or t.s in ('print',)):
                if t.s == 'write' and call:
                    c = match_close(toks, nx)
                    parts = split_args(toks[nx + 1:c])
                    if len(parts) > 1:
                        buf = []
                        okk = True
                        for a in parts:
                            at = text(a).strip()
                            if len(a) and len([x for x in a if x.t not in ('ws', 'comment')]) == 1 and a[0 if a[0].t != 'ws' else 1].t == 'str' and at[0] == '"' and not any(ch in at for ch in '{}`\\'):
                                buf.append(at[1:-1])
                            elif '`' in at: okk = False
                            else: buf.append('{' + at + '}')
                        if okk:
                            toks[i:c + 1] = [Tok('cooked', 'put(`' + ''.join(buf) + '`)')]
                            changed_names = True
                            break
                        warn('write(a, b): put separates arguments with a space (arguments contain a backtick: join them by hand)')
                t.s = FUNCS[t.s]
            elif t.s in FUNC_AS_METHOD and call:
                t.s = METHODS[t.s]
      if not changed_names: break

    # 2. len(E), E.len, E.len(), E.cnt, E.count()
    changed = True
    while changed:
        changed = False
        for i, t in enumerate(toks):
            if t.t == 'id' and t.s in ('len',):
                p = sig(toks, i, -1); nx = sig(toks, i, 1)
                is_member = p >= 0 and toks[p].t == 'op' and toks[p].s in ('.', '?.')
                if nx < len(toks) and toks[nx].s == ':' : continue          # ключ объекта [len: 3]
                if 'len' in DEFS and not is_member: continue                # своя переменная или функция len
                if is_member and 'len' in KEYS and not (nx < len(toks) and toks[nx].s == '(') and toks[sig(toks, p, -1)].t not in ('str', 'bq'):
                    if t.t != 'checked': warn('.len left as is: the program has a field named len (use #x where it means length)')
                    t.t = 'checked'; continue
                if not is_member and not (nx < len(toks) and toks[nx].s == '('):
                    # len как значение: только аргумент вида map(len)
                    if not (p >= 0 and toks[p].s in ('(', ',') and nx < len(toks) and toks[nx].s in (')', ',')): continue
                if not is_member and nx < len(toks) and toks[nx].t == 'op' and toks[nx].s == '(' and toks[nx - 1].t != 'ws' or (not is_member and nx < len(toks) and toks[nx].s == '('):
                    c = match_close(toks, nx)
                    if c < 0: continue
                    inner = toks[nx + 1:c]
                    # аргумент должен быть один (нет запятых верхнего уровня)
                    d = 0; comma = False
                    for x in inner:
                        if x.t == 'op':
                            if x.s in '([{': d += 1
                            elif x.s in ')]}': d -= 1
                            elif x.s == ',' and d == 0: comma = True
                    if comma: continue
                    body = text(inner).strip()
                    rep = '#' + body if is_chain(inner) else '#(' + body + ')'
                    toks[i:c + 1] = [Tok('cooked', wrap_len(toks, i, c, rep))]; changed = True; break
                if not is_member and t.s == 'len' and not (nx < len(toks) and toks[nx].s == '('):
                    toks[i] = Tok('cooked', '#_'); changed = True; break
                if is_member:
                    # E.len  /  E.len()
                    end = i
                    q = sig(toks, i, 1)
                    if q < len(toks) and toks[q].t == 'op' and toks[q].s == '(':
                        c = match_close(toks, q)
                        if c == sig(toks, q, 1): end = c
                    pp = sig(toks, p, -1)
                    if pp < 0 or (toks[pp].t == 'op' and toks[pp].s in ('(', ',')) or toks[pp].t == 'nl':
                        toks[p:end + 1] = [Tok('cooked', '#_')]; changed = True; break
                    st = chain_start(toks, pp)
                    e_txt = text(toks[st:pp + 1])
                    toks[st:end + 1] = [Tok('cooked', wrap_len(toks, st, end, '#' + e_txt))]; changed = True; break
            if t.t == 'id' and t.s in ('cnt', 'count') and t.s not in KEYS and t.s not in FUNS:
                p = sig(toks, i, -1); nx = sig(toks, i, 1)
                if p >= 0 and toks[p].t == 'op' and toks[p].s in ('.', '?.') and nx < len(toks) and toks[nx].s == '(':
                    if nx < len(toks) and toks[nx].s == '(' and match_close(toks, nx) == sig(toks, nx, 1) or not (nx < len(toks) and toks[nx].s == '('):
                        end = i
                        if nx < len(toks) and toks[nx].s == '(': end = match_close(toks, nx)
                        st = chain_start(toks, sig(toks, p, -1))
                        e_txt = text(toks[st:sig(toks, p, -1) + 1])
                        toks[st:end + 1] = [Tok('cooked', wrap_len(toks, st, end, '#' + e_txt))]; changed = True; break
                    else:
                        c = match_close(toks, nx); arg = text(toks[nx + 1:c]).strip()
                        if arg.startswith('"') or arg.startswith("'"): continue   # count(подстрока) у строк остаётся
                        st = chain_start(toks, sig(toks, p, -1))
                        e_txt = text(toks[st:sig(toks, p, -1) + 1])
                        toks[st:c + 1] = [Tok('cooked', wrap_len(toks, st, c, '#' + e_txt + '.keep(' + arg + ')'))]; changed = True; break
    # 3. infix where/select (до `in`, чтобы операнды были целыми)
    toks = migrate_lowwords(toks)
    # 4. in -> has
    toks = migrate_in(lex(text(toks)))
    return toks


def split_args(inner):
    parts = []; cur = []; d = 0
    for x in inner:
        if x.t == 'op':
            if x.s in '([{': d += 1
            elif x.s in ')]}': d -= 1
            elif x.s == ',' and d == 0: parts.append(cur); cur = []; continue
        cur.append(x)
    if any(x.t not in ('ws', 'comment') for x in cur) or parts: parts.append(cur)
    return parts


def wrap_len(toks, st, end, rep):
    """(#E) — в скобках, если дальше идёт постфикс; иначе голое #E, когда контекст безопасен"""
    nx = sig(toks, end, 1)
    pv = sig(toks, st, -1)
    postfix_next = nx < len(toks) and toks[nx].t == 'op' and toks[nx].s in ('.', '?.', '[', '(')
    prev_ok = pv < 0 or toks[pv].t in ('nl',) or (toks[pv].t == 'op' and toks[pv].s in ('(', ',', '=', ':=', '->', '[', '+', '-', '*', '/', '%', '==', '!=', '<', '>', '<=', '>=', '..', '+=', '-=', '*=', '/=', '{', ';', ':')) or (toks[pv].t == 'kw' and toks[pv].s in ('return', 'and', 'or', 'not', 'is', 'when', 'in', 'else'))
    if postfix_next or not prev_ok: return '(' + rep + ')'
    return rep


def migrate_lowwords(toks):
    """X where F select G  ->  X.keep(F).map(G) (в пределах строки, на верхнем уровне скобок)"""
    out = toks[:]
    i = 0
    while i < len(out):
        t = out[i]
        if t.t == 'id' and t.s in INFIX and (i == 0 or out[i - 1].t == 'ws') and i + 1 < len(out) and out[i + 1].t == 'ws':
            # выражение слева — от начала «выражения»: после = := -> return ( , [ или начала строки
            d = 0; j = i - 1
            while j >= 0:
                x = out[j]
                if x.t == 'nl': break
                if x.t == 'op':
                    if x.s in ')]}': d += 1
                    elif x.s in '([{':
                        if d == 0: break
                        d -= 1
                    elif d == 0 and x.s in ('=', ':=', '->', ',', '+=', '-=', '*=', '/='): break
                if d == 0 and x.t == 'kw' and x.s in ('return',): break
                j -= 1
            st = j + 1
            while out[st].t == 'ws': st += 1
            # выражение справа — до следующего where/select, закрывающей скобки, запятой или конца строки
            d = 0; k = i + 1
            while k < len(out):
                x = out[k]
                if x.t == 'nl': break
                if x.t == 'op':
                    if x.s in '([{': d += 1
                    elif x.s in ')]}':
                        if d == 0: break
                        d -= 1
                    elif x.s in (',', '::') and d == 0: break
                if d == 0 and x.t == 'id' and x.s in INFIX and out[k - 1].t == 'ws': break
                k += 1
            en = k
            while out[en - 1].t == 'ws': en -= 1
            left = text(out[st:i]).rstrip(); right = text(out[i + 1:en]).strip()
            meth = 'map' if t.s in ('select', 'sel') else 'keep'
            if not is_chain(out[st:i]) and not left.endswith(')'):
                left = '(' + left + ')'
            out[st:en] = [Tok('cooked', left + '.' + meth + '(' + right + ')')]
            i = st + 1; continue
        i += 1
    return out


def migrate_in(toks):
    out = toks[:]
    while True:
        idx = -1
        for i in range(len(out) - 1, -1, -1):
            if out[i].t == 'kw' and out[i].s == 'in': idx = i; break
        if idx < 0: return out
        # левый операнд
        d = 0; j = idx - 1
        while j >= 0:
            x = out[j]
            if x.t == 'ws' or x.t == 'comment': j -= 1; continue
            if x.t == 'nl': break
            if x.t == 'op':
                if x.s in ')]}': d += 1
                elif x.s in '([{':
                    if d == 0: break
                    d -= 1
                elif d == 0 and x.s in STOP_L: break
            if d == 0 and x.t == 'kw' and x.s in STOP_L: break
            j -= 1
        st = j + 1
        while out[st].t == 'ws': st += 1
        # правый
        d = 0; k = idx + 1
        while k < len(out):
            x = out[k]
            if x.t == 'nl' or x.t == 'comment': break
            if x.t == 'op':
                if x.s in '([{': d += 1
                elif x.s in ')]}':
                    if d == 0: break
                    d -= 1
                elif d == 0 and x.s in STOP_L: break
            if d == 0 and x.t == 'kw' and x.s in STOP_L: break
            k += 1
        en = k
        while out[en - 1].t == 'ws': en -= 1
        left = text(out[st:idx]).strip(); right = text(out[idx + 1:en]).strip()
        if not left:   # (in xs) — дырка слева
            new = right + ' has _'
        else:
            if not is_chain(out[idx + 1:en]) and not right.startswith('('): right = '(' + right + ')'
            new = right + ' has ' + left
        out[st:en] = [Tok('cooked', new)]


def classify(rhs):
    r = rhs.strip()
    if r.startswith('"') or r.startswith("'") or r.startswith('`'): return 'str'
    if r.startswith('[:]'): return 'obj'
    if r.startswith('['):
        tk = lex(r); c = match_close(tk, 0)
        d = 0; prev = None
        inner = [x for x in tk[1:c] if x.t not in ('ws',)]
        for k, x in enumerate(inner):
            if x.t == 'op':
                if x.s in '([{': d += 1
                elif x.s in ')]}': d -= 1
                elif x.s == ':' and d == 0 and k > 0 and inner[k - 1].t in ('id', 'str', 'num'): return 'obj'
        return 'arr'
    return None


def late(s):
    types = {}
    for m in re.finditer(r'(?m)^\s*([A-Za-z_][A-Za-z_0-9]*)\s*(?::=|=)(?!=)\s*(.+)$', s):
        t = classify(m.group(2)); n = m.group(1)
        if n in types and types[n] != t: types[n] = None
        else: types[n] = t
    toks = lex(s)
    changed = True
    while changed:
        changed = False
        for i, t in enumerate(toks):
            if t.t != 'id' or t.s not in ('remove', 'rem', 'repeat'): continue
            p = sig(toks, i, -1); nx = sig(toks, i, 1)
            if not (p >= 0 and toks[p].t == 'op' and toks[p].s in ('.', '?.')): continue
            if not (nx < len(toks) and toks[nx].s == '(' and toks[nx - 1].t != 'ws'): continue
            c = match_close(toks, nx)
            if c < 0: continue
            pp = sig(toks, p, -1)
            st = chain_start(toks, pp)
            recv = text(toks[st:pp + 1]).strip()
            arg = text(toks[nx + 1:c]).strip()
            if t.s == 'repeat':
                toks[st:c + 1] = [Tok('cooked', wrap_len(toks, st, c, recv + ' * ' + (arg if re.fullmatch(r'[\w.]+', arg) else '(' + arg + ')')))]
                changed = True; break
            kind = None
            if pp == st:
                if toks[st].t == 'str': kind = 'str'
                elif toks[st].t == 'id': kind = types.get(toks[st].s)
            elif toks[st].t == 'op' and toks[st].s == '[' and match_close(toks, st) == pp: kind = classify(recv)
            if kind is None and arg.startswith('"'): kind = 'obj'
            if kind == 'str': t.s = 'del'
            elif kind == 'arr': t.s = 'pop'
            elif kind == 'obj': t.s = 'remove'
            else:
                warn('.%s(%s): receiver type unknown (array: pop(i), string: del(i), object: remove(key))' % (t.s, arg)); t.s = 'remove' if t.s == 'rem' else t.s; t.t = 'checked'
            if kind: t.t = 'checked'; changed = True; break
    return text(toks)


def migrate(src):
    DEFS.clear(); KEYS.clear(); FUNS.clear()
    d, k, f = scan_names(lex(src)); DEFS.update(d); KEYS.update(k); FUNS.update(f)
    src = re.sub(r'\b(request|req)\.word\(\)', r'\1.line().trim()', src)
    src = re.sub(r'\b(request|req)\.int\(\)', r'\1.line().int', src)
    src = re.sub(r'\b(request|req)\.word\(', r'\1.lines_trimmed(', src)
    src = re.sub(r'\b(request|req)\.int\(', r'\1.lines_ints(', src)
    src = re.sub(r'\b(request|req)\.lines_trimmed\(([^()]*)\)', r'\1.lines().take(\2).map(_.trim()).list()', src)
    src = re.sub(r'\b(request|req)\.lines_ints\(([^()]*)\)', r'\1.lines().take(\2).map(int).list()', src)
    toks = migrate_tokens(lex(src))
    s = text(toks)
    return late(s)


def main():
    args = sys.argv[1:]
    if not args: print(__doc__); return
    out = None; to_stdout = False
    if args[0] == '-o': out = args[1]; args = args[2:]
    elif args[0] == '--stdout': to_stdout = True; args = args[1:]
    for f in args:
        src = open(f, encoding='utf-8').read()
        sys.stderr.write('') if False else None
        res = migrate(src)
        if to_stdout: sys.stdout.write(res)
        elif out: open(out, 'w', encoding='utf-8').write(res)
        elif res != src:
            open(f + '.bak', 'w', encoding='utf-8').write(src)
            open(f, 'w', encoding='utf-8').write(res)


if __name__ == '__main__':
    main()
