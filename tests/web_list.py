from pathlib import Path
s=Path('speaker/main/control_page.h').read_text('utf8').split('<script>')[1].split('</script>')[0]
Path('classic.js').write_text(s,encoding='utf8')
frag=s[s.index(' const hits='):s.index(' let fm=s.source')]
Path('listcheck.js').write_text("""const assert=require('assert');let el={dataset:{},replaceChildren(){this.list=[]},append(b){this.list.push(b)},get childElementCount(){return this.list.length}},$=()=>el,txt=()=>{},document={createElement(){return {classList:{toggle(){}}}}};let chosen;function tune(f){chosen=f}
function show(s){"""+frag+"""}
for(let f=0;f<206;f++){let b=Array(52).fill('0');b[f>>2]=(1<<(f%4)).toString(16);show({scan_id:f+1,scan_bits:b.join('')});assert.equal(el.list.length,1);el.list[0].onclick();assert.equal(chosen,875+f)}
show({scan_id:1,scan_bits:'f'.repeat(52)});assert.equal(el.list.length,206);show({scan_id:2,scan_bits:'0'.repeat(52)});assert.equal(el.list.length,0);console.log('Web list PASS 206 + empty/full')""",encoding='utf8')
