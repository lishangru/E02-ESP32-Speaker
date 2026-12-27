import json,pathlib,subprocess
root=pathlib.Path(__file__).resolve().parent
rows=json.loads((root/'vectors.json').read_text('utf-8-sig'))
with (root/'cases.inc').open('w',encoding='ascii') as f:
 for row in rows:
  j=json.dumps(row['payload'],ensure_ascii=False,separators=(',',':')).encode()
  f.write('{%s,%s,%s,"%s","%s"},\n'%(row['type'],row['sid'],row['seq'],''.join('\\x%02x'%c for c in j),row['wire_hex']))
