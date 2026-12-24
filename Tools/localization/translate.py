#!/usr/bin/env python3
"""Generate translated U7Revisited Lua scripts from a translated Ultima VII usecode.

Usage: translate.py <U7Revisited dir> <translated STATIC/USECODE> <lang> [--report file]

Writes Data/Lang/<lang>/Scripts/*.lua for every script that contains at least one
translated string. Original scripts are never modified.
"""
import argparse
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ucmap  # noqa: E402

SKIP_LINE = re.compile(r'\b(debug_print|log|print|console_log|require|dofile)\s*\(')
LOGIC_LINE = re.compile(r'\btype\s*\(')
LIT = re.compile(r'"((?:[^"\\\n]|\\.)*)"')

SEG = re.compile(r'~+|\*')
LUA_WORDS = {'number', 'string', 'table', 'nil', 'boolean', 'function', 'userdata', 'thread'}
KEYWORD = re.compile(r'^[A-Za-z][A-Za-z0-9_\'-]*$')
ANSWER_CALL = re.compile(r'\b(add_answer|remove_answer|cmps|compare_answer|ask_answer|ask_mult\w*|select_answer)\s*\(')
INFRA_FILES = {'global_flags_and_constants.lua', 'u7_engine_api.lua', 'compat_aliases.lua', 'activity_common.lua'}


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
    return s.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t')


def norm(s):
    s = s.replace('@', '"').replace('\u201e', '"').replace('\u201c', '"')
    s = re.sub(r'\s+', ' ', s)
    s = re.sub(r'\s*([,.!?;:])\s*', r'\1 ', s)
    return s.strip().lower()


def strip_wrap(s):
    m = re.match(r'^([\s"@]*)(.*?)([\s"@*]*)$', s, re.S)
    return m.group(1), m.group(2), m.group(3)


class Translator:
    def __init__(self, perfunc):
        self.exact = collections.defaultdict(collections.Counter)      # en -> {tr: n}
        self.byfunc = collections.defaultdict(dict)                    # f -> {en: tr}
        self.normed = collections.defaultdict(collections.Counter)     # norm(en) -> {tr: n}
        self.concat = collections.defaultdict(collections.Counter)     # norm(concat) -> {tr concat: n}
        for f, pairs in perfunc.items():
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
        return None, None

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
    a = ap.parse_args()

    en = ucmap.parse_dis(os.path.join(a.u7r, 'Data/usecode.dis'))
    trn = ucmap.parse_bin(a.usecode, ucmap.DE_CHARS)
    perfunc, st = ucmap.build(en, trn)
    print('usecode alignment:', dict(st))
    tr = Translator(perfunc)

    src = os.path.join(a.u7r, 'Data/Scripts')
    dst = os.path.join(a.u7r, 'Data/Lang', a.lang, 'Scripts')
    os.makedirs(dst, exist_ok=True)
    stats = collections.Counter()
    missing = collections.Counter()
    for fn in sorted(os.listdir(src)):
        if not fn.endswith('.lua') or fn in INFRA_FILES:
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
