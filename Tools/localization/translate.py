#!/usr/bin/env python3
"""Generate translated U7Revisited Lua scripts from a translated Ultima VII usecode.

Usage: translate.py <U7Revisited dir> <translated STATIC/USECODE> <lang> [--report file]

Writes Data/Lang/<lang>/Scripts/*.lua for every script that contains at least one
translated string. Original scripts are never modified.
"""
import argparse
import difflib
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ucmap  # noqa: E402

SKIP_LINE = re.compile(r'\b(debug_print|debug_npc|dbg|log|print|console_log|require|dofile)\s*\(')
LOGIC_LINE = re.compile(r'\btype\s*\(')
LIT = re.compile(r'"((?:[^"\\\n]|\\.)*)"')

SEG = re.compile(r'~+|\*')
LUA_WORDS = {'number', 'string', 'table', 'nil', 'boolean', 'function', 'userdata', 'thread'}
KEYWORD = re.compile(r'^[A-Za-z][A-Za-z0-9_\'-]*$')
ANSWER_CALL = re.compile(r'\b(add_answer|remove_answer|cmps|compare_answer|ask_answer|ask_mult\w*|select_answer)\s*\(')
INFRA_FILES = {'global_flags_and_constants.lua', 'u7_engine_api.lua', 'compat_aliases.lua', 'activity_common.lua'}
# Scripts left in the original language: their word lists are cut differently in the
# translated usecode, so a mapped version mixes both languages.
KEEP_ORIGINAL = {'object_sign_0820.lua'}


def answer_literals(text):
    """Literals offered as answers or compared with something (answer keywords)."""
    found = set()
    for m in ANSWER_CALL.finditer(text):
        depth, i = 0, m.end() - 1
        while i < len(text):
            c = text[i]
            if c == '"':
                j = i + 1
                while j < len(text) and text[j] != '"':
                    j += 2 if text[j] == '\\' else 1
                found.add(unescape(text[i + 1:j]))
                i = j
            elif c == '(':
                depth += 1
            elif c == ')':
                depth -= 1
                if depth == 0:
                    break
            i += 1
    for m in re.finditer(r'[=~]=\s*"((?:[^"\\\n]|\\.)*)"', text):
        found.add(unescape(m.group(1)))
    for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"\s*[=~]=', text):
        found.add(unescape(m.group(1)))
    return found


def unescape(s):
    return re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t'}.get(m.group(1), m.group(1)), s)


def escape(s):
    return s.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t').replace('\r', '\\r')


def norm(s):
    s = s.replace('@', '"').replace('\u201e', '"').replace('\u201c', '"')
    s = re.sub(r'\s+', ' ', s)
    s = re.sub(r'\s*([,.!?;:])\s*', r'\1 ', s)
    return s.strip().lower()


def letters(s):
    """Only lower-case letters and single spaces: the base for fuzzy comparisons."""
    return re.sub(r' +', ' ', re.sub(r'[^a-z ]+', '', s.lower().replace('~', ' '))).strip()


def flatten(s):
    """Lower-case s with quotes unified and whitespace or ~ runs collapsed; returns (text, index map)."""
    out, idx, space = [], [], False
    for i, ch in enumerate(s):
        if ch in '@\u201e\u201c':
            ch = '"'
        if ch == '~' or ch.isspace():
            if space:
                continue
            ch, space = ' ', True
        else:
            space = False
        out.append(ch.lower())
        idx.append(i)
    return ''.join(out), idx


def sentence_bounds(s):
    """Cut positions in s: start, end, paragraph breaks and after sentence ends."""
    bounds = {0, len(s)}
    for m in re.finditer(r'~+', s):
        bounds.update((m.start(), m.end()))
    for m in re.finditer(r'[.!?;:][@"\']?\s+', s):
        bounds.add(m.end())
    return sorted(bounds)


def strip_wrap(s):
    m = re.match(r'^([\s"@]*)(.*?)([\s"@*]*)$', s, re.S)
    return m.group(1), m.group(2), m.group(3)


class Translator:
    def __init__(self, perfunc):
        self.exact = collections.defaultdict(collections.Counter)      # en -> {tr: n}
        self.byfunc = collections.defaultdict(dict)                    # f -> {en: tr}
        self.normed = collections.defaultdict(collections.Counter)     # norm(en) -> {tr: n}
        self.concat = collections.defaultdict(collections.Counter)     # norm(concat) -> {tr concat: n}
        self.pairs = collections.defaultdict(list)                     # f -> [(en, tr)] for partial matches
        self._fuzzy_pool = None
        for f, pairs in perfunc.items():
            self.pairs[f] = [(e, r) for e, r in pairs if len(e) > 20]
            for en, tr in pairs:
                if not en.strip():
                    continue
                self.exact[en][tr] += 1
                self.byfunc[f].setdefault(en, tr)
                self.normed[norm(strip_wrap(en)[1])][tr] += 1
            # Paragraph (~~) and page (*) breaks: the Lua scripts often split one usecode string there.
            for en, tr in pairs:
                es = [x for x in SEG.split(en) if x.strip()]
                ts = [x for x in SEG.split(tr) if x.strip()]
                if len(es) > 1 and len(es) == len(ts):
                    for e, s in zip(es, ts):
                        self.exact[e][s] += 1
                        self.byfunc[f].setdefault(e, s)
                        self.normed[norm(strip_wrap(e)[1])][s] += 1
            for w in range(2, 7):
                for i in range(len(pairs) - w + 1):
                    win = pairs[i:i + w]
                    self.concat[norm(strip_wrap(''.join(e for e, _ in win))[1])][''.join(t for _, t in win)] += 1

    @staticmethod
    def best(counter):
        return counter.most_common(1)[0][0] if counter else None

    def lookup(self, s, func):
        """Return (translation, method) or (None, None). s uses " not @ for quotes as written in Lua."""
        cands = [s, s.replace('"', '@')]
        for c in cands:
            if func is not None and c in self.byfunc.get(func, {}):
                return self._requote(self.byfunc[func][c], s), 'func'
        for c in cands:
            if c in self.exact:
                return self._requote(self.best(self.exact[c]), s), 'exact'
        lead, core, trail = strip_wrap(s)
        if core:
            n = norm(core)
            for table, how in ((self.normed, 'norm'), (self.concat, 'concat')):
                if n in table:
                    t = self.best(table[n])
                    _, tcore, _ = strip_wrap(t.replace('@', '"'))
                    return lead + tcore + trail, how
        part = self._partial(s, func)
        if part is not None:
            return part, 'part'
        fuzzy = self._fuzzy(s, func)
        if fuzzy is not None:
            return fuzzy, 'fuzzy'
        return None, None

    def _fuzzy(self, s, func):
        """The Lua text was edited after extraction (typos fixed, shortened with "...", quotes changed):
        accept a close match on the whole string, or on the start of a longer one."""
        lead, core, trail = strip_wrap(s)
        key = letters(core)
        if len(key) < 20:
            return None
        if self._fuzzy_pool is None:
            self._fuzzy_pool = collections.defaultdict(list)
            for f, pairs in self.pairs.items():
                for en, tr in pairs:
                    self._fuzzy_pool[f].append((letters(en), en, tr))
        groups = [self._fuzzy_pool.get(func, [])] if func is not None else []
        groups.append([c for f, v in self._fuzzy_pool.items() if f != func for c in v])
        for candidates in groups:
            best = None
            for ckey, en, tr in candidates:
                if abs(len(ckey) - len(key)) <= len(key) * 0.15:
                    target, whole = ckey, True
                elif len(ckey) > len(key):
                    target, whole = ckey[:len(key)], False
                else:
                    continue
                sm = difflib.SequenceMatcher(None, key, target, autojunk=False)
                if sm.real_quick_ratio() < 0.88 or sm.quick_ratio() < 0.88:
                    continue
                r = sm.ratio()
                if r >= 0.88 and (best is None or r > best[0]):
                    best = (r, en, tr, whole, len(target) / max(len(ckey), 1))
            if best:
                _, en, tr, whole, share = best
                if whole:
                    piece = tr
                else:
                    bounds = sentence_bounds(tr)
                    end = min((b for b in bounds if b > 0), key=lambda b: abs(b - len(tr) * share))
                    piece = tr[:end]
                piece = re.sub(r'\s*~+\s*', ' ', piece).replace('@', '"').strip()
                _, pcore, _ = strip_wrap(piece)
                return (lead + pcore + trail) if pcore else None
        return None

    def _partial(self, s, func):
        """s is only a piece of a longer usecode string (the Lua scripts split it differently):
        cut the matching piece out of the translation at the nearest sentence boundaries."""
        lead, core, trail = strip_wrap(s)
        fcore, _ = flatten(core)
        if len(fcore) < 12:
            return None
        hits, scope = [], None
        groups = ([('func', self.pairs.get(func, []))] if func is not None else []) + \
            [('all', [p for k, v in self.pairs.items() if k != func for p in v])]
        for scope, candidates in groups:
            for en, tr in candidates:
                fen, idx = flatten(en)
                pos = fen.find(fcore)
                if pos >= 0:
                    hits.append((en, tr, idx[pos], idx[pos + len(fcore) - 1] + 1))
            if hits:
                break
        # Outside the script's own function, only trust an unambiguous match.
        if not hits or (scope == 'all' and len({(h[0], h[1]) for h in hits}) > 1):
            return None
        en, tr, start, end = hits[0]
        bounds = sentence_bounds(tr)
        ts = min(bounds, key=lambda b: abs(b - len(tr) * start / len(en)))
        te = min(bounds, key=lambda b: abs(b - len(tr) * end / len(en)))
        if te <= ts:
            return None
        piece = re.sub(r'\s*~+\s*', ' ', tr[ts:te]).replace('@', '"').strip()
        _, pcore, _ = strip_wrap(piece)
        return (lead + pcore + trail) if pcore else None

    @staticmethod
    def _requote(t, original):
        # keep the quoting style of the Lua literal (" vs @)
        if '@' in original:
            return t
        return t.replace('@', '"')


def guess_function(text, tr):
    """Pick the usecode function sharing the most exact strings with a script."""
    lits = set(unescape(m.group(1)) for m in LIT.finditer(text))
    best, score = None, 0
    for f, d in tr.byfunc.items():
        sc = sum(1 for l in lits if l in d or l.replace('"', '@') in d)
        if sc > score:
            best, score = f, sc
    return best if score >= 2 else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('u7r')
    ap.add_argument('usecode')
    ap.add_argument('lang')
    ap.add_argument('--report')
    ap.add_argument('--extra', help='file with "english<TAB>translation" lines for texts not in the usecode')
    a = ap.parse_args()

    en = ucmap.parse_dis(os.path.join(a.u7r, 'Data/usecode.dis'))
    trn = ucmap.parse_bin(a.usecode, ucmap.DE_CHARS)
    perfunc, st = ucmap.build(en, trn)
    print('usecode alignment:', dict(st))
    tr = Translator(perfunc)
    extra = {}
    if a.extra:
        for line in open(a.extra, encoding='utf-8'):
            line = line.rstrip('\n')
            if line and not line.startswith('#') and '\t' in line:
                k, v = line.split('\t', 1)
                extra[k.replace('\\n', '\n')] = v.replace('\\n', '\n')

    src = os.path.join(a.u7r, 'Data/Scripts')
    dst = os.path.join(a.u7r, 'Data/Lang', a.lang, 'Scripts')
    os.makedirs(dst, exist_ok=True)
    stats = collections.Counter()
    missing = collections.Counter()
    for fn in sorted(os.listdir(src)):
        if not fn.endswith('.lua') or fn in INFRA_FILES or fn in KEEP_ORIGINAL:
            continue
        text = open(os.path.join(src, fn), encoding='utf-8', errors='surrogateescape').read()
        func = guess_function(text, tr)
        answers = answer_literals(text)
        out_lines = []
        changed = False
        for line in text.split('\n'):
            if SKIP_LINE.search(line) or line.lstrip().startswith('--') or LOGIC_LINE.search(line):
                out_lines.append(line)
                continue

            def rep(m):
                nonlocal changed
                s = unescape(m.group(1))
                if not re.search(r'[A-Za-z]{2}', s) or s in LUA_WORDS:
                    return m.group(0)
                # Single words may be identifiers; translate them only when they are answer keywords.
                if KEYWORD.match(s) and s not in answers:
                    return m.group(0)
                if s in extra:
                    t, how = extra[s], 'extra'
                else:
                    t, how = tr.lookup(s, func)
                if t is None:
                    stats['miss'] += 1
                    missing[s] += 1
                    return m.group(0)
                stats[how] += 1
                if t == s:
                    return m.group(0)
                changed = True
                return '"' + escape(t) + '"'

            out_lines.append(LIT.sub(rep, line))
        if changed:
            with open(os.path.join(dst, fn), 'w', encoding='utf-8', errors='surrogateescape') as fh:
                fh.write('\n'.join(out_lines))
            stats['files'] += 1
    total = sum(v for k, v in stats.items() if k != 'files')
    print('scripts written:', stats['files'], 'literals:', total,
          'translated: %.1f%%' % (100.0 * (total - stats['miss']) / max(total, 1)), dict(stats))
    if a.report:
        with open(a.report, 'w', encoding='utf-8') as fh:
            for s, c in missing.most_common():
                fh.write('%d\t%s\n' % (c, s.replace('\n', '\\n')))


if __name__ == '__main__':
    main()
