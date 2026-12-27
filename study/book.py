from pathlib import Path
from html import escape as e
base=Path(__file__).resolve().parent
root=base.parent
src={p.name:p for p in (root/'src').rglob('*') if p.is_file()}
src['vector.py']=root/'tools/semantic/vector.py'
toc=[]; body=[]
for l in (base/'lessons.txt').read_text().splitlines():
 if not l:continue
 t=e(l[1:])
 if l.startswith('#'):
  n=len(toc)+1
  toc.append(f'<a href="#c{n}"><small>{n:02}</small> {t}</a>')
  body.append(f'<h2 id="c{n}"><small>第 {n:02} 讲</small>{t}</h2>')
 elif l.startswith('@'):
  f,a,b=l[1:].split();p=src[f];lines=p.read_text().splitlines()
  code='\n'.join(f'<i>{j:3}</i> {e(lines[j-1])}'.rstrip() for j in range(int(a),int(b)+1))
  body.append(f'<details><summary>展开源码　{p.relative_to(root)}　L{a}–{b}</summary><pre>{code}</pre></details>')
 elif l.startswith('|'):
  if not body[-1].endswith('</table>'):body.append('<table></table>')
  tag='th' if body[-1]=='<table></table>' else 'td'
  body[-1]=body[-1][:-8]+'<tr>'+''.join(f'<{tag}>{s}</{tag}>' for s in t.split('|'))+'</tr></table>'
 elif l.startswith('~'):body.append('<pre>'+t.replace('↵','\n')+'</pre>')
 elif l.startswith('>'):body.append('<div class="flow">'+''.join('<b>'+x+'</b>' for x in t.split('→'))+'</div>')
 elif l.startswith('!'):body.append('<aside>'+t+'</aside>')
 elif l.startswith('+'):body.append('<h3>'+t+'</h3>')
 else:body.append('<p>'+e(l)+'</p>')
(base/'读懂 MyDB.html').write_text((base/'book.in').read_text().replace('TOC',''.join(toc)).replace('CONTENT',''.join(body)))
print(len(toc),len(body))
