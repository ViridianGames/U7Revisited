"""Build an English->translated string map from two Ultima VII usecode versions.

English side: Data/usecode.dis (U7Revisited disassembly).
Translated side: the translated binary STATIC/USECODE.
Strings are paired by the order in which the code pushes them (opcode 0x1D),
so differently split string tables still line up."""
import re,struct,collections
OPLEN={0x02:11,0x04:3,0x05:3,0x06:3,0x07:5,0x12:3,0x1C:3,0x1D:3,0x1E:3,0x1F:3,0x21:3,0x24:3,0x26:3,0x2F:3,0x31:5,0x38:4,0x39:4,0x42:3,0x43:3,0x44:2,0x46:3,0x47:3}
def oplen(op): return OPLEN.get(op,1)
DE_CHARS={0x02:'ü',0x03:'é',0x05:'ä',0x11:'Ä',0x14:'ö',0x17:'Ö',0x18:'Ü',0x1c:'ß',0x84:'"',0x93:'"'}
def decode(b,table): return ''.join(table.get(c,chr(c)) for c in b)
def parse_bin(path,table):
    d=open(path,'rb').read(); i=0; out={}
    while i+4<=len(d):
        fid,size=struct.unpack_from('<HH',d,i); body=d[i+4:i+4+size]; i+=4+size
        dsz=struct.unpack_from('<H',body,0)[0]; data=body[2:2+dsz]; p=2+dsz
        argc,localc,next=struct.unpack_from('<HHH',body,p); p+=6+2*next
        code=body[p:]; seq=[]; j=0
        while j<len(code):
            op=code[j]
            if op in (0x1C,0x1D):
                off=struct.unpack_from('<H',code,j+1)[0]; e=data.find(b'\0',off)
                seq.append(decode(data[off:e],table))
            j+=oplen(op)
        strs=[decode(x,table) for x in data.split(b'\0')[:-1]]
        out[fid]=(strs,seq)
    return out
def parse_dis(path):
    out={}; cur=None; labels={}; last=None
    for line in open(path,encoding='latin-1'):
        m=re.match(r'\s*\.funcnumber\s+([0-9A-F]+)H',line)
        if m: cur=int(m.group(1),16); labels={}; out[cur]=([],[]); continue
        m=re.match(r"(L[0-9A-F]+):\s+db\s+'(.*)'\s*$",line)
        if m and cur is not None: last=m.group(1); labels[last]=m.group(2); out[cur][0].append(m.group(2)); continue
        m=re.match(r"\s+db\s+'(.*)'\s*$",line)
        if m and cur is not None and last in labels: labels[last]+=m.group(1); out[cur][0][-1]=labels[last]; continue
        m=re.match(r"(L[0-9A-F]+):\s+db\s+00\s*$",line)
        if m and cur is not None: labels[m.group(1)]=''; continue
        m=re.match(r'[0-9A-F]{4}: 1[CD] [0-9A-F ]+\s+(?:pushs|addsi)\s+(L[0-9A-F]+)',line)
        if m and cur is not None: out[cur][1].append(labels[m.group(1)])
    return out
def q(s): return s.replace('@','"')
def build(en,tr):
    """returns per-function list of (en,tr) pairs and stats"""
    perfunc={}; st=collections.Counter()
    for f,(es,eseq) in en.items():
        if f not in tr: st['missing']+=1; continue
        ts,tseq=tr[f]
        if len(eseq)==len(tseq): perfunc[f]=list(zip(eseq,tseq)); st['code']+=1
        elif len(es)==len(ts): perfunc[f]=list(zip(es,ts)); st['table']+=1
        else: st['unaligned']+=1
    return perfunc,st
