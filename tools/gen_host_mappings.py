"""Generate src/jvm/host_mapping_data.inc from local Minecraft mappings.

Sources (local caches / files):
  - 1.8.9 notch-mcp.srg / notch-srg.srg / notch-srg.srg + 1.8.9.jar hierarchy
  - 1.21.4 client official mappings (ProGuard txt) + Forge joined.tsrg + 1.21.4.jar hierarchy
  - 26.3 official jar hierarchy and member signatures
Optional manual overrides live in tools/host_mapping_overrides.json.
"""
from pathlib import Path
import zipfile, struct, re, json, sys, pickle

ROOT = Path(__file__).resolve().parent.parent
TMP = Path(r'C:\Windows\Temp\opencode')
GRADLE = Path(r'C:\Users\23521\.gradle\caches')
MC = Path(r'C:\Users\23521\AppData\Roaming\.minecraft\versions')
OUT = ROOT / 'src' / 'jvm' / 'host_mapping_data.cpp'
REPORT = ROOT / 'out' / 'mapping'
REPORT.mkdir(parents=True, exist_ok=True)


def parse_classfile(data):
    p = 8
    n = struct.unpack_from('>H', data, p)[0]; p += 2
    cp = [None] * n
    i = 1
    while i < n:
        tag = data[p]; p += 1
        if tag == 1:
            l = struct.unpack_from('>H', data, p)[0]; p += 2
            cp[i] = data[p:p+l].decode('utf-8', 'replace'); p += l
        elif tag in (3, 4):
            p += 4
        elif tag in (5, 6):
            p += 8; i += 1
        elif tag in (7, 8, 16, 19, 20):
            cp[i] = struct.unpack_from('>H', data, p)[0]; p += 2
        elif tag in (9, 10, 11, 12, 17, 18):
            p += 4
        elif tag == 15:
            p += 3
        else:
            raise ValueError(f'bad cp tag {tag}')
        i += 1
    def utf(idx): return None if idx == 0 else cp[idx]
    def clazz(idx): return None if idx == 0 else cp[cp[idx]]
    access, this_idx, super_idx = struct.unpack_from('>HHH', data, p); p += 6
    ic = struct.unpack_from('>H', data, p)[0]; p += 2
    interfaces = [clazz(struct.unpack_from('>H', data, p + 2*k)[0]) for k in range(ic)]
    p += 2*ic
    def skip_members(p):
        cnt = struct.unpack_from('>H', data, p)[0]; p += 2
        out = []
        for _ in range(cnt):
            acc, ni, di, ac = struct.unpack_from('>HHHH', data, p); p += 8
            name = utf(ni); desc = utf(di)
            for _ in range(ac):
                alen = struct.unpack_from('>I', data, p+2)[0]; p += 6 + alen
            out.append((acc, name, desc))
        return out, p
    fields, p = skip_members(p)
    methods, p = skip_members(p)
    return {'name': clazz(this_idx), 'super': clazz(super_idx), 'interfaces': [x for x in interfaces if x],
            'fields': fields, 'methods': methods, 'access': access}


def load_jar_classes(path, filter_fn=None):
    out = {}
    with zipfile.ZipFile(path) as z:
        for n in z.namelist():
            if not n.endswith('.class'): continue
            if n.startswith('META-INF/') or n.endswith('module-info.class') or n.endswith('package-info.class'): continue
            name = n[:-6]
            if filter_fn and not filter_fn(name): continue
            try:
                out[name] = parse_classfile(z.read(n))
            except Exception as e:
                print('WARN parse fail', path.name, n, e, file=sys.stderr)
    return out


PRIMS = {'void':'V','boolean':'Z','byte':'B','char':'C','short':'S','int':'I','long':'J','float':'F','double':'D'}


def dot_type_to_desc(t):
    t = t.strip()
    dims = 0
    while t.endswith('[]'):
        dims += 1
        t = t[:-2]
    if t in PRIMS:
        base = PRIMS[t]
    else:
        base = 'L' + t.replace('.', '/') + ';'
    return '[' * dims + base


def translate_descriptor(desc, class_map):
    out = []; i = 0
    while i < len(desc):
        c = desc[i]
        if c == 'L':
            j = desc.find(';', i)
            if j < 0: out.append(desc[i:]); break
            name = desc[i+1:j]
            out.append('L' + class_map.get(name, name) + ';')
            i = j + 1
        else:
            out.append(c); i += 1
    return ''.join(out)


def escape_c(s):
    if s is None: return 'nullptr'
    r = []
    for ch in s:
        o = ord(ch)
        if ch == '\\': r.append('\\\\')
        elif ch == '"': r.append('\\"')
        elif ch == '\n': r.append('\\n')
        elif ch == '\r': r.append('\\r')
        elif ch == '\t': r.append('\\t')
        elif o < 32 or o > 126: r.append('\\%03o' % (o & 0xff))
        else: r.append(ch)
    return '"' + ''.join(r) + '"'


def parse_srg(path):
    cl = {}; fd = {}; md = {}
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        if line.startswith('CL: '):
            _, a, b = line.split(' ', 2); cl[a] = b
        elif line.startswith('FD: '):
            _, a, b = line.split(' ', 2)
            ac, af = a.rsplit('/', 1); bc, bf = b.rsplit('/', 1)
            fd[(ac, af)] = (bc, bf)
        elif line.startswith('MD: '):
            parts = line.split(' ')
            if len(parts) != 5: continue
            _, a, adesc, b, bdesc = parts
            ac, am = a.rsplit('/', 1); bc, bm = b.rsplit('/', 1)
            md[(ac, am, adesc)] = (bc, bm, bdesc)
    return cl, fd, md


def build_legacy():
    srg_dir = GRADLE / r'minecraft\de\oceanlabs\mcp\mcp_stable\22\srgs'
    nm_cl, nm_fd, nm_md = parse_srg(srg_dir / 'notch-mcp.srg')
    ns_cl, ns_fd, ns_md = parse_srg(srg_dir / 'notch-srg.srg')
    jar = load_jar_classes(MC / r'1.8.9\1.8.9.jar')
    entries = []
    name_to_id = {}
    for jar_name, info in jar.items():
        mcp = nm_cl.get(jar_name, jar_name)
        cid = len(entries)
        entries.append({'jar': jar_name, 'notch': jar_name, 'mcp': mcp, 'info': info, 'id': cid})
        name_to_id[jar_name] = cid
        name_to_id.setdefault(mcp, cid)
    anc = []
    for e in entries:
        seen = []; queue = [e['jar']]
        while queue:
            cur = queue.pop(0)
            if cur in seen or cur not in jar: continue
            seen.append(cur)
            info = jar[cur]
            if info['super']: queue.append(info['super'])
            queue.extend(info['interfaces'])
        anc.append([name_to_id[x] for x in seen if x in name_to_id])
    cl_notch_to_mcp = {e['notch']: e['mcp'] for e in entries}
    fields = []; methods = []
    for e in entries:
        cid = e['id']; jar_name = e['jar']; mcp_cls = e['mcp']
        for acc, fname, fdesc in e['info']['fields']:
            mcp_field = nm_fd.get((jar_name, fname), (mcp_cls, fname))[1]
            srg_entry = ns_fd.get((jar_name, fname))
            srg_field = srg_entry[1] if srg_entry else mcp_field
            canon = translate_descriptor(fdesc, cl_notch_to_mcp)
            fields.append((cid, fname, mcp_field, srg_field, canon))
        for acc, mname, mdesc in e['info']['methods']:
            mcp_entry = nm_md.get((jar_name, mname, mdesc))
            if mcp_entry:
                mcp_method = mcp_entry[1]
                srg_entry = ns_md.get((jar_name, mname, mdesc))
                srg_method = srg_entry[1] if srg_entry else mcp_method
            else:
                mcp_method = mname
                srg_entry = ns_md.get((jar_name, mname, mdesc))
                srg_method = srg_entry[1] if srg_entry else mname
            canon = translate_descriptor(mdesc, cl_notch_to_mcp)
            methods.append((cid, mname, mcp_method, srg_method, canon))
    return {'entries': entries, 'name_to_id': name_to_id, 'ancestors': anc,
            'fields': fields, 'methods': methods}


def build_modern(overrides):
    official_items = {}
    cur = None
    for raw in (TMP / 'client-1.21.4.txt').read_text(encoding='utf-8', errors='replace').splitlines():
        if not raw.strip() or raw.startswith('#'): continue
        if not raw.startswith(' '):
            m = re.match(r'(.+) -> (.+):$', raw)
            if m:
                official = m.group(1).replace('.', '/')
                # ProGuard prints readable com.mojang classes with dots even
                # in the right-hand (obfuscated) column; normalize both sides
                # to JVM internal names so jar/tsrg joins and descriptors match.
                obf = m.group(2).replace('.', '/')
                cur = {'official': official, 'obf': obf, 'fields': {}, 'methods': []}
                official_items[obf] = cur
            continue
        if cur is None: continue
        s = raw.strip()
        if not s or s.startswith('#') or ' -> ' not in s: continue
        left, obf_name = s.rsplit(' -> ', 1)
        left = re.sub(r'^\d+:\d+:', '', left)
        if '(' in left:
            m = re.match(r'^(\S+) (\S+?)\((.*)\)$', left)
            if not m: print('WARN method parse', left, file=sys.stderr); continue
            ret, name, args = m.groups()
            params = [] if not args.strip() else [a.strip() for a in args.split(',')]
            desc = '(' + ''.join(dot_type_to_desc(a) for a in params) + ')' + dot_type_to_desc(ret)
            cur['methods'].append([obf_name, name, desc, None, None])
        else:
            m = re.match(r'^(\S+) (\S+)$', left)
            if not m: print('WARN field parse', left, file=sys.stderr); continue
            typ, name = m.groups()
            cur['fields'][obf_name] = [name, dot_type_to_desc(typ), None]
    official_to_obf = {c['official']: c['obf'] for c in official_items.values()}
    for obf_cls, c in official_items.items():
        keyed = {}
        for entry in c['methods']:
            obf_name, name, desc = entry[0], entry[1], entry[2]
            obf_desc = translate_descriptor(desc, official_to_obf)
            entry[3] = obf_desc
            keyed[(obf_name, obf_desc)] = entry
        c['methods_keyed'] = keyed
    tsrg_classes = {}
    cur_cls = None
    for line in (TMP / 'joined-1.21.4-zip.tsrg').read_text(encoding='utf-8', errors='replace').splitlines():
        if not line or line.startswith('tsrg2'): continue
        if not line.startswith('\t'):
            parts = line.split(' ')
            cur_cls = parts[0] if parts else None
            tsrg_classes[cur_cls] = {'fields': {}, 'methods': {}}
        elif line.startswith('\t\t'):
            continue
        else:
            parts = line[1:].split(' ')
            if len(parts) >= 3 and '(' in parts[1]:
                tsrg_classes[cur_cls]['methods'][(parts[0], parts[1])] = parts[2]
            elif len(parts) >= 2:
                tsrg_classes[cur_cls]['fields'][parts[0]] = parts[1]
    missing_srg_f = missing_srg_m = 0
    for obf_cls, c in official_items.items():
        t = tsrg_classes.get(obf_cls, {'fields': {}, 'methods': {}})
        for fobf, fdata in c['fields'].items():
            srg = t['fields'].get(fobf)
            if not srg: missing_srg_f += 1; srg = fdata[0]
            fdata[2] = srg
        for key, entry in c['methods_keyed'].items():
            srg = t['methods'].get(key)
            if not srg: missing_srg_m += 1; srg = entry[1]
            entry[4] = srg
    print('modern srg missing fields', missing_srg_f, 'methods', missing_srg_m, file=sys.stderr)
    jar = load_jar_classes(MC / r'1.21.4\1.21.4.jar', lambda n: n in official_items)
    obf_to_official = {obf: c['official'] for obf, c in official_items.items()}
    order = list(official_items.keys())
    m_classes = []
    for obf in order:
        c = official_items[obf]
        info = jar.get(obf)
        m_classes.append({'id': len(m_classes), 'obf': obf, 'official': c['official'], 'info': info,
                          'fields': c['fields'], 'methods': c['methods_keyed']})
    official_to_id = {c['official']: c['id'] for c in m_classes}
    def resolve_cls(name):
        if not name: return None
        official = obf_to_official.get(name, name)
        return official_to_id.get(official)
    m_anc = []
    for c in m_classes:
        seen = []; queue = [c['id']]
        while queue:
            cid = queue.pop(0)
            if cid is None or cid in seen: continue
            seen.append(cid)
            info = m_classes[cid]['info']
            if info:
                for s in ([info['super']] if info['super'] else []) + info['interfaces']:
                    sid = resolve_cls(s)
                    if sid is not None: queue.append(sid)
        m_anc.append(seen)
    def want_n(name):
        return name.startswith('net/minecraft/') or name.startswith('com/mojang/')
    n_jar = load_jar_classes(MC / r'26.3 (Fabric)\26.3 (Fabric).jar', want_n)
    class_renames = overrides.get('class_renames', {})
    member_renames = overrides.get('member_renames', {})
    # link classes
    n_count = len(m_classes)
    n_name_to_id = {}
    for c in m_classes:
        official = c['official']
        candidates = []
        if official in n_jar: candidates.append(official)
        mapped = class_renames.get(official)
        if mapped: candidates.append(mapped)
        # inner class prefix rename
        if '$' in official:
            base, inner = official.split('$', 1)
            bm = class_renames.get(base)
            if bm: candidates.append(bm + '$' + inner)
        nname = None
        for cand in candidates:
            if cand in n_jar:
                nname = cand; break
        c['official26'] = nname
        if nname: n_name_to_id[nname] = c['id']
    # unmatched classes for used-ish set (all classes referenced by string literals; computed later too)
    n_only = []
    for nname, ninfo in n_jar.items():
        if nname in n_name_to_id: continue
        cid = n_count; n_count += 1
        n_name_to_id[nname] = cid
        n_only.append({'id': cid, 'obf': None, 'official': None, 'official26': nname, 'n_info': ninfo})
    all_classes = []
    for c in m_classes:
        all_classes.append({'id': c['id'], 'obf': c['obf'], 'official': c['official'], 'official26': c['official26'],
                            'm_info': c['info'], 'n_info': n_jar.get(c['official26']) if c['official26'] else None,
                            'is_m': True, 'm': c})
    for c in n_only:
        all_classes.append({'id': c['id'], 'obf': None, 'official': None, 'official26': c['official26'],
                            'm_info': None, 'n_info': c['n_info'], 'is_m': False, 'm': None})
    # N hierarchy
    n_anc = []
    for c in all_classes:
        nname = c['official26']
        if not nname or not c['n_info']:
            n_anc.append(m_anc[c['id']] if c['is_m'] else [c['id']])
            continue
        seen = []; queue = [nname]
        while queue:
            cur = queue.pop(0)
            if cur in seen: continue
            seen.append(cur)
            info = n_jar.get(cur)
            if not info: continue
            if info['super']: queue.append(info['super'])
            queue.extend(info['interfaces'])
        ids = []
        for x in seen:
            lid = n_name_to_id.get(x)
            if lid is not None and lid not in ids: ids.append(lid)
        if c['id'] not in ids: ids.insert(0, c['id'])
        n_anc.append(ids)
    m_to_n_class = {c['official']: (c['official26'] or c['official']) for c in m_classes}
    def m_desc_to_n(desc):
        return translate_descriptor(desc, m_to_n_class)
    modern_fields = []
    modern_methods = []
    unlinked = []
    for c in m_classes:
        nname = c['official26']
        ninfo = n_jar.get(nname) if nname else None
        n_fields_by_name = {}; n_fields_by_desc = {}
        n_methods_by_key = {}; n_methods_by_name = {}
        if ninfo:
            for acc, fn, fd in ninfo['fields']:
                n_fields_by_name.setdefault(fn, []).append((acc, fn, fd))
                n_fields_by_desc.setdefault(fd, []).append((acc, fn, fd))
            for acc, mn, md in ninfo['methods']:
                n_methods_by_key[(mn, md)] = (acc, mn, md)
                n_methods_by_name.setdefault(mn, []).append((acc, mn, md))
        class_over = member_renames.get(c['official'], {})
        for fobf, fdata in c['fields'].items():
            official, desc_m, srg = fdata
            n_target_desc = m_desc_to_n(desc_m)
            linked = None
            ov = class_over.get(official) or class_over.get(fobf)
            if ov and isinstance(ov, dict) and ov.get('field'):
                spec = ov['field']
                nfn = spec.get('name', official) if isinstance(spec, dict) else spec
                for x in (ninfo['fields'] if ninfo else []):
                    if x[1] == nfn: linked = x; break
            if not linked and ninfo:
                cands = [x for x in n_fields_by_name.get(official, []) if x[2] == n_target_desc]
                if len(cands) == 1: linked = cands[0]
                if not linked:
                    cands = n_fields_by_desc.get(n_target_desc, [])
                    if len(cands) == 1: linked = cands[0]
            nf_name = linked[1] if linked else None
            nf_desc = linked[2] if linked else None
            modern_fields.append((c['id'], fobf, official, srg, nf_name, desc_m, nf_desc))
            if not linked:
                unlinked.append(('field', c['official'], official, desc_m))
        for (mobf, mobf_desc), entry in c['methods'].items():
            _, official, desc_m, obf_desc, srg = entry
            n_target_desc = m_desc_to_n(desc_m)
            linked = None
            ov = class_over.get(official) or class_over.get(mobf)
            if ov and isinstance(ov, dict) and ov.get('method'):
                spec = ov['method']
                want_name = spec.get('name', official) if isinstance(spec, dict) else spec
                want_params = spec.get('params') if isinstance(spec, dict) else None
                for x in (ninfo['methods'] if ninfo else []):
                    if x[1] != want_name: continue
                    if want_params is not None and not x[2].startswith(want_params): continue
                    linked = x; break
            if not linked and ninfo:
                linked = n_methods_by_key.get((official, n_target_desc))
                if not linked and ')' in n_target_desc:
                    params = n_target_desc[:n_target_desc.find(')')+1]
                    cands = [x for x in n_methods_by_name.get(official, []) if x[2].startswith(params)]
                    if len(cands) == 1: linked = cands[0]
            nm_name = linked[1] if linked else None
            nm_desc = linked[2] if linked else None
            modern_methods.append((c['id'], mobf, official, srg, nm_name, desc_m, nm_desc))
            if not linked:
                unlinked.append(('method', c['official'], official, desc_m))
    return {'all_classes': all_classes, 'm_classes': m_classes, 'n_only': n_only, 'jar': jar, 'n_jar': n_jar,
            'm_anc': m_anc, 'n_anc': n_anc, 'fields': modern_fields, 'methods': modern_methods,
            'm_name_to_id': {c['official']: c['id'] for c in m_classes}, 'n_name_to_id': n_name_to_id,
            'unlinked': unlinked}


def collect_literals():
    lits = set(); chunks = []
    for p in (ROOT / 'src').rglob('*'):
        if p.name in ('host_mapping_data.inc', 'host_mapping_data.cpp', 'host_mapping.cpp', 'host_revision_data.inc'):
            continue
        if p.suffix.lower() in ('.cpp', '.hpp', '.h', '.inc'):
            s = p.read_text(encoding='utf-8', errors='replace')
            chunks.append(s)
            for m in re.finditer(r'"((?:[^"\\]|\\.)*)"', s):
                literal = m.group(1)
                lits.add(literal)
                # Host profiles often carry only descriptors such as "()Lggb;"
                # or "(Lbcy;)V". Class names embedded in descriptors must join
                # the used-class closure so their member rows are generated.
                for class_name in re.findall(r'L([A-Za-z0-9_/$]+);', literal):
                    lits.add(class_name)
    return lits, '\0'.join(chunks)


def main():
    overrides = {}
    ov_path = ROOT / 'tools' / 'host_mapping_overrides.json'
    if ov_path.exists():
        overrides = json.loads(ov_path.read_text(encoding='utf-8'))
    legacy = build_legacy()
    modern = build_modern(overrides)
    lits, text = collect_literals()
    # used classes
    legacy_used = set()
    for e in legacy['entries']:
        dotted = e['mcp'].replace('/', '.')
        if e['notch'] in lits or e['mcp'] in text or dotted in text:
            legacy_used.add(e['id'])
    l_closure = set()
    for cid in legacy_used:
        l_closure.update(legacy['ancestors'][cid])
    modern_used = set()
    for c in modern['m_classes']:
        dotted = c['official'].replace('/', '.')
        if c['obf'] in lits or c['official'] in text or dotted in text:
            modern_used.add(c['id'])
    m_closure = set()
    n_closure = set()
    for cid in modern_used:
        m_closure.update(modern['m_anc'][cid])
        n_closure.update(modern['n_anc'][cid])
    member_classes = m_closure | n_closure
    print('used legacy', len(legacy_used), 'closure', len(l_closure),
          'used modern', len(modern_used), 'm_closure', len(m_closure), 'n_closure', len(n_closure),
          'member_classes', len(member_classes), file=sys.stderr)
    # filter member rows
    l_fields = [r for r in legacy['fields'] if r[0] in l_closure]
    l_methods = [r for r in legacy['methods'] if r[0] in l_closure]
    m_fields = [r for r in modern['fields'] if r[0] in member_classes]
    m_methods = [r for r in modern['methods'] if r[0] in member_classes]
    print('rows legacy fields/methods', len(l_fields), len(l_methods),
          'modern fields/methods', len(m_fields), len(m_methods), file=sys.stderr)
    # Fix legacy srg fallbacks: use mcp-srg join where notch-srg missing? report
    l_missing_srg_f = sum(1 for r in legacy['fields'] if r[2] == r[3] and r[1] != r[3])
    l_anon = sum(1 for r in legacy['methods'] if r[2] != r[1] and r[2] == r[3])
    print('legacy fields with srg fallback', l_missing_srg_f, 'methods srg fallback (named)', l_anon, file=sys.stderr)
    # Build modern name map sorted
    # dedupe names: if collision different id, prefer M obf? report
    name_entries = {}
    for c in modern['all_classes']:
        for variant in ('obf', 'official', 'official26'):
            n = c.get(variant)
            if n is None: continue
            if n in name_entries and name_entries[n] != c['id']:
                print('WARN modern class name collision', n, name_entries[n], c['id'], file=sys.stderr)
                continue
            name_entries[n] = c['id']
    modern_name_sorted = sorted(name_entries.items(), key=lambda kv: kv[0])
    legacy_name_entries = {}
    for e in legacy['entries']:
        if e['notch'] in legacy_name_entries and legacy_name_entries[e['notch']] != e['id']:
            print('WARN legacy notch collision', e['notch'], file=sys.stderr); continue
        legacy_name_entries[e['notch']] = e['id']
        if e['mcp'] in legacy_name_entries and legacy_name_entries[e['mcp']] != e['id']:
            print('WARN legacy mcp collision', e['mcp'], file=sys.stderr); continue
        legacy_name_entries[e['mcp']] = e['id']
    legacy_name_sorted = sorted(legacy_name_entries.items(), key=lambda kv: kv[0])
    # Write C++ data
    lines = []
    w = lines.append
    w('// Generated by tools/gen_host_mappings.py. Do not edit by hand.')
    w('// Legacy: 1.8.9 (notch / MCP / SRG); Modern: 1.21.4 (obf / official / SRG) + 26.3 official.')
    w('#include "host_names.hpp"')
    w('')
    w('namespace opendrip {')
    # Legacy classes
    w(f'extern const uint32_t kLegacyClassCount = {len(legacy["entries"])};')
    w('extern const HostLegacyClass kLegacyClasses[] = {')
    for e in legacy['entries']:
        w(f'    {{{escape_c(e["notch"])}, {escape_c(e["mcp"])}}},')
    w('};')
    w(f'extern const uint32_t kLegacyNameCount = {len(legacy_name_sorted)};')
    w('extern const HostNameRow kLegacyNames[] = {')
    for name, cid in legacy_name_sorted:
        w(f'    {{{escape_c(name)}, {cid}}},')
    w('};')
    # legacy ancestors flat + offsets
    flat = []; offs = [0]
    for lst in legacy['ancestors']:
        flat.extend(lst); offs.append(len(flat))
    w(f'extern const uint32_t kLegacyAncestorCount = {len(flat)};')
    w('extern const uint32_t kLegacyAncestors[] = {')
    for i in range(0, len(flat), 24):
        w('    ' + ', '.join(str(x) for x in flat[i:i+24]) + ',')
    w('};')
    w(f'extern const uint32_t kLegacyAncestorOffsets[] = {{' + ', '.join(str(x) for x in offs) + '};')
    # legacy fields/methods
    lf = sorted(l_fields, key=lambda r: (r[0], r[4]))
    lm = sorted(l_methods, key=lambda r: (r[0], r[4]))
    lf_off = [0] * (len(legacy['entries']) + 1)
    idx = 0
    for cid in range(len(legacy['entries'])):
        while idx < len(lf) and lf[idx][0] < cid: idx += 1
        lf_off[cid] = idx
        # compute end
        j = idx
        while j < len(lf) and lf[j][0] == cid: j += 1
        if cid == len(legacy['entries']) - 1: lf_off[cid+1] = j
    # simpler recompute offsets properly
    def offsets_for(rows, n):
        offs = [0] * (n + 1); p = 0
        for cid in range(n):
            offs[cid] = p
            while p < len(rows) and rows[p][0] == cid: p += 1
        offs[n] = p
        return offs
    lf_off = offsets_for(lf, len(legacy['entries']))
    lm_off = offsets_for(lm, len(legacy['entries']))
    w(f'extern const uint32_t kLegacyFieldCount = {len(lf)};')
    w('extern const HostLegacyMember kLegacyFields[] = {')
    for r in lf:
        w(f'    {{{r[0]}, {escape_c(r[1])}, {escape_c(r[2])}, {escape_c(r[3])}, {escape_c(r[4])}}},')
    w('};')
    w('extern const uint32_t kLegacyFieldOffsets[] = {' + ', '.join(str(x) for x in lf_off) + '};')
    w(f'extern const uint32_t kLegacyMethodCount = {len(lm)};')
    w('extern const HostLegacyMember kLegacyMethods[] = {')
    for r in lm:
        w(f'    {{{r[0]}, {escape_c(r[1])}, {escape_c(r[2])}, {escape_c(r[3])}, {escape_c(r[4])}}},')
    w('};')
    w('extern const uint32_t kLegacyMethodOffsets[] = {' + ', '.join(str(x) for x in lm_off) + '};')
    # Modern classes
    w(f'extern const uint32_t kModernClassCount = {len(modern["all_classes"])};')
    w('extern const HostModernClass kModernClasses[] = {')
    for c in modern['all_classes']:
        w(f'    {{{escape_c(c["obf"])}, {escape_c(c["official"])}, {escape_c(c["official26"])}}},')
    w('};')
    w(f'extern const uint32_t kModernNameCount = {len(modern_name_sorted)};')
    w('extern const HostNameRow kModernNames[] = {')
    for name, cid in modern_name_sorted:
        w(f'    {{{escape_c(name)}, {cid}}},')
    w('};')
    for label, ancs in (('M', modern['m_anc']), ('N', modern['n_anc'])):
        flat = []; offs = [0]
        for lst in ancs:
            flat.extend(lst); offs.append(len(flat))
        w(f'extern const uint32_t kModern{label}AncestorCount = {len(flat)};')
        w(f'extern const uint32_t kModern{label}Ancestors[] = {{')
        for i in range(0, len(flat), 24):
            w('    ' + ', '.join(str(x) for x in flat[i:i+24]) + ',')
        w('};')
        w(f'extern const uint32_t kModern{label}AncestorOffsets[] = {{' + ', '.join(str(x) for x in offs) + '};')
    mf = sorted(m_fields, key=lambda r: (r[0], r[5], r[2]))
    mm = sorted(m_methods, key=lambda r: (r[0], r[5], r[2]))
    mf_off = offsets_for(mf, len(modern['all_classes']))
    mm_off = offsets_for(mm, len(modern['all_classes']))
    w(f'extern const uint32_t kModernFieldCount = {len(mf)};')
    w('extern const HostModernMember kModernFields[] = {')
    for r in mf:
        w(f'    {{{r[0]}, {escape_c(r[1])}, {escape_c(r[2])}, {escape_c(r[3])}, {escape_c(r[4])}, {escape_c(r[5])}, {escape_c(r[6])}}},')
    w('};')
    w('extern const uint32_t kModernFieldOffsets[] = {' + ', '.join(str(x) for x in mf_off) + '};')
    w(f'extern const uint32_t kModernMethodCount = {len(mm)};')
    w('extern const HostModernMember kModernMethods[] = {')
    for r in mm:
        w(f'    {{{r[0]}, {escape_c(r[1])}, {escape_c(r[2])}, {escape_c(r[3])}, {escape_c(r[4])}, {escape_c(r[5])}, {escape_c(r[6])}}},')
    w('};')
    w('extern const uint32_t kModernMethodOffsets[] = {' + ', '.join(str(x) for x in mm_off) + '};')
    w('')
    w('} // namespace opendrip')
    OUT.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    print('wrote', OUT, OUT.stat().st_size, 'bytes', len(lines), 'lines', file=sys.stderr)
    # report unmatched for genuinely used classes: restrict used to classes with literal exact obf or official in text (same heuristic)
    # produce unmatched report by matching source files' strings to class names defined near lookups is hard; dump unlinked for all member_classes
    unlinked = []
    for kind, cls, member, desc in modern['unlinked']:
        # find class id
        cid = modern['m_name_to_id'].get(cls)
        if cid in member_classes:
            unlinked.append((kind, cls, member, desc))
    with open(REPORT / 'unlinked-26.3-members.txt', 'w', encoding='utf-8') as f:
        for row in unlinked:
            f.write('\t'.join(row) + '\n')
    with open(REPORT / 'unlinked-26.3-classes.txt', 'w', encoding='utf-8') as f:
        for c in modern['m_classes']:
            if not c['official26']:
                f.write(f"{c['obf']}\t{c['official']}\n")
    print('unlinked members in closure', len(unlinked), file=sys.stderr)

if __name__ == '__main__':
    main()
