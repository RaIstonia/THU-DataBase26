from pathlib import Path
import json, hashlib, re
base = Path(__file__).resolve().parent
root = base.parent
paths = sorted((root/'src').rglob('*.cpp')) + sorted((root/'src').rglob('*.h'))
paths += [root/p for p in ['Makefile','CMakeLists.txt','testcase.yml','README.md','study/practice.sql','tools/semantic/notes.sql','tools/semantic/vector.py','tools/semantic/score.py','tools/semantic/test_sql.py','tools/semantic/setup.sh','study/space.py','tools/semantic/sample.txt','study/README.md']]
files = {p.relative_to(root).as_posix():p.read_text() for p in paths}
names = {p.stem:p.relative_to(root).as_posix() for p in paths if p.suffix in ('.cpp','.py')}
cards = []
for line in (base/'cards.txt').read_text().splitlines():
    if line.startswith('#'):
        group = line[1:]
        continue
    ref,q,a,f,b = line.split('|')
    file,n = ref.split()
    cards.append([group,names[file],int(n),q,a,f,b])
signature = hashlib.sha256(json.dumps(files,sort_keys=True).encode()).hexdigest()[:10]
data = json.dumps([files,cards,json.loads((base/'ranks.json').read_text()),signature],ensure_ascii=False).replace('<','\\u003c')
(base/'答辩手册.html').write_text((base/'page.in').read_text().replace('__DATA__',data))
print(len(files),len(cards),signature)
