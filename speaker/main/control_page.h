#pragma once
static const char CONTROL_PAGE[]=R"PAGE(<!doctype html>
<html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>随听 · 音箱控制</title>
<style>
*{box-sizing:border-box}body{background:#0c151b;color:#eef6fb;font:15px system-ui,"Microsoft Yahei";max-width:640px;margin:auto;padding:18px 14px 44px;color-scheme:dark}
header,.line{display:flex;align-items:center;justify-content:space-between;gap:9px}header{margin:8px 4px 23px}b{font-size:18px}small,label{color:#a0b7c1;font-size:13px}
section{background:#14242d;padding:17px;border:1px solid #263943;margin:13px 0;border-radius:20px}button,input{font:inherit;background:#243944;color:inherit;border:0;border-radius:11px;padding:12px;min-width:0;accent-color:#66e0c5}button{cursor:pointer;touch-action:manipulation;flex:1}button:active{transform:scale(.96)}.on,.primary{background:#74e4ca;color:#083731;font-weight:650}input[type=range]{padding:0;width:100%;height:28px}h1{font:600 55px ui-monospace,monospace;letter-spacing:-3px;margin:16px 0 5px}h1 span{font:17px system-ui;letter-spacing:0;color:#8cdbcc}.row{display:flex;gap:7px;margin-top:12px}.row>*{flex:1;padding:11px 5px}h3{margin:0 0 10px;overflow-wrap:anywhere}.accent{color:#74e4ca}#hint{position:sticky;top:0;z-index:1;background:#563b24;color:#ffd49b;border-radius:12px;padding:10px}#hint:empty{display:none}#stations{display:grid;grid-template-columns:repeat(3,1fr)}[hidden]{display:none!important}.sp{margin-top:17px}#meta{margin:24px 0}#pass{width:60%}#time{font:24px monospace}
</style>
<header><b>随听　<small>BOARD 01</small></b><small id="net">等待连接</small></header>
<div id="hint" role="status"></div>
<section id="login"><b>连接音箱</b><p>输入音箱热点密码后即可控制。</p><form class="line"><input id="pass" type="password" placeholder="热点密码" required><button class="primary">连接</button></form></section>
<main hidden>
<div class="row"><button id="fm" onclick="cmd('source_fm')">FM 收音</button><button id="bt" onclick="cmd('source_bt')">蓝牙音频</button></div>
<section>
<div id="radio"><div class="line"><small>FM　87.5 – 108 MHz</small><small id="signal"></small></div>
<h1><output id="freq"></output> <span>MHz</span></h1>
<input id="dial" aria-label="频率" type="range" min="875" max="1080" oninput="$('freq').value=(this.value/10).toFixed(1)" onchange="tune(+this.value)">
<div class="row"><button onclick="cmd('fm_seek',0)">向下搜</button><button onclick="tune(S.fm_frequency-1)">− 0.1</button><button onclick="tune(S.fm_frequency+1)">+ 0.1</button><button onclick="cmd('fm_seek',1)">向上搜</button></div>
<div class="row" id="stations"></div>
<div class="row"><select id="slot" aria-label="收藏"></select><button onclick="cmd('preset_select',+$('slot').value)">收听收藏</button><button onclick="cmd('preset_save',+$('slot').value)">保存当前</button></div>
<button style="width:100%;margin-top:10px" onclick="cmd('fm_scan')">全频搜台 · 约 20 秒</button>
<p id="scanInfo" role="status"></p><div id="hits" style="display:grid;grid-template-columns:repeat(3,1fr);gap:8px"></div></div>
<div id="music"><small>E02</small><div id="meta"><h3 id="title"></h3><small id="artist"></small></div>
<div class="row"><button onclick="cmd('previous')">上一首</button><button id="play" class="primary" onclick="cmd(S.playing?'pause':'play')"></button><button onclick="cmd('next')">下一首</button></div></div>
<div class="line sp"><label for="vol">音量　<output id="pct"></output></label><button style="flex:none;padding:6px 14px" id="mute" onclick="cmd('volume',S.volume?0:restore)"></button></div>
<input type="range" id="vol" min="0" max="127" oninput="$('pct').value=Math.round(this.value/1.27)+'%'" onchange="cmd('volume',+this.value)">
</section>
<section><div class="line"><b>夜灯</b><button id="power" style="flex:none" onclick="cmd('bluetooth',+!S.bluetooth_enabled)"></button></div><div class="row" id="lamps"></div></section>
<section><div class="line"><b>电源</b><strong id="bat" class="accent"></strong></div><p id="charging"></p><small id="qi"></small></section>
<section><div class="line"><b>时钟与闹钟</b><span id="time"></span></div><div class="row"><button onclick="sync()">同步本机日期与时间</button></div><div class="row"><input type="time" aria-label="闹钟" id="alarm"><button onclick="setAlarm()">保存时间</button><button id="enable" onclick="cmd('alarm_enable',+!S.alarm_enabled)"></button></div>
<div class="row" id="ring"><button onclick="cmd('alarm_snooze')">贪睡 5 分钟</button><button onclick="cmd('alarm_stop')">结束本次</button></div></section>
</main>
<script>
const $=id=>document.getElementById(id),txt=(id,s)=>$(id).textContent=s,show=(id,b)=>$(id).hidden=!b,pad=n=>String(n).padStart(2,'0'),hm=m=>m<0?'--:--':pad(Math.floor(m/60))+':'+pad(m%60)
let key=sessionStorage.key||'',S={},restore=32,pending=false,edit=false,polling=false
for(let f of [972,953,1047,931])$('stations').insertAdjacentHTML('beforeend','<button onclick="tune('+f+')">'+(f/10).toFixed(1)+'</button>')
for(let [i,n] of ['关闭','30%','60%','100%'].entries())$('lamps').insertAdjacentHTML('beforeend','<button onclick="cmd(\'lamp\','+i+')">'+n+'</button>')
for(let i=0;i<3;i++)$('slot').add(new Option('',i))
$('alarm').oninput=()=>edit=true
document.querySelector('form').onsubmit=e=>{e.preventDefault();key=$('pass').value;refresh()}
async function request(body){
 let ac=new AbortController(),tm=setTimeout(()=>ac.abort(),5500)
 try{let res=await fetch('/api/'+(body?'command':'state'),{method:body?'POST':'GET',headers:{'X-Speaker-Key':key,'Content-Type':'application/json'},body:body?JSON.stringify(body):undefined,signal:ac.signal})
 if(res.status==401){key='';sessionStorage.removeItem('key');show('login',true);document.querySelector('main').hidden=true;throw Error('密码不正确')}
 if(!res.ok)throw Error('操作未完成，请检查设备状态再试')
 return await res.json()}finally{clearTimeout(tm)}}
async function cmd(op,value,datetime){
 if(pending)return;pending=true
 try{await request({op,value,datetime});if(op=='alarm_set')edit=false;txt('hint','');setTimeout(refresh,100)}
 catch(e){txt('hint',e.message)}finally{pending=false}}
function tune(f){cmd('fm_tune',Math.min(1080,Math.max(875,f)))}
function setAlarm(){let v=$('alarm').value;if(v)cmd('alarm_set',Number(v.slice(0,2))*60+Number(v.slice(3)))}
function sync(){let d=new Date();cmd('clock_sync',undefined,d.getFullYear()+'-'+pad(d.getMonth()+1)+'-'+pad(d.getDate())+' '+pad(d.getHours())+':'+pad(d.getMinutes())+':'+pad(d.getSeconds()))}
async function refresh(){
 if(!key||polling||pending)return;polling=true
 try{let s=await request();S=s;sessionStorage.key=key;show('login',false);document.querySelector('main').hidden=false;txt('net','● 在线　'+hm(s.clock_minute));$('net').className='accent'
 const hits=$('hits'),bits=s.scan_bits||''
 const stamp=[s.scan_id,bits,s.scanning,s.fm_busy,s.fm_frequency,s.fm_result].join(':')
 if(hits.dataset.stamp!==stamp){
  hits.dataset.stamp=stamp;hits.replaceChildren()
  if(s.scan_id&&!s.scanning)for(let i=0;i<206;i++){
   if(!(parseInt(bits[i>>2],16)&(1<<(i%4))))continue
   let f=i+875,b=document.createElement('button')
   b.textContent=(f/10).toFixed(1);b.classList.toggle('on',f===s.fm_frequency)
   b.disabled=s.fm_busy;b.onclick=()=>tune(f);hits.append(b)
  }
  txt('scanInfo',s.scanning?'正在扫描 87.5–108.0 MHz…':s.fm_result?'调谐失败，保留上次结果':!s.scan_id?'':hits.childElementCount?'搜到 '+hits.childElementCount+' 个频率 · 点选收听':'未搜到电台，已返回原频率')
 }
 let fm=s.source=='fm'||s.fm_busy
 let bt=s.source=='bt'&&!fm;show('radio',fm);show('music',bt);$('fm').classList.toggle('on',fm);$('bt').classList.toggle('on',bt)
 if(!$('dial').matches(':active')){$('dial').value=s.fm_frequency;$('freq').value=(s.fm_frequency/10).toFixed(1)}
 txt('signal',s.fm_busy?'调谐中…':s.fm_dbuv.toFixed(1)+' dBµV')
 if(s.fm_result&&!s.fm_busy)txt('hint','调谐失败，请检查收音芯片')
 s.presets.forEach((v,i)=>$('slot').options[i].text='P'+(i+1)+' · '+(v?(v/10).toFixed(1):'空'))
 txt('title',s.connected?s.title||'蓝牙已连接':'等待蓝牙连接');txt('artist',s.artist||'');txt('play',s.playing?'暂停':'播放');txt('power',s.bluetooth_enabled?'关闭蓝牙':'开启蓝牙')
 if(s.volume)restore=s.volume
 if(!$('vol').matches(':active')){$('vol').value=s.volume;$('pct').value=Math.round(s.volume/1.27)+'%'}
 txt('mute',s.volume?'静音':'恢复音量')
 Array.from($('lamps').children).forEach((b,i)=>b.classList.toggle('on',!!(s.valid&4096)&&i==s.lamp))
 txt('bat',s.valid&16?(s.battery_mv/1000).toFixed(2)+' V · 约 '+s.battery_percent+'%':'等待采样')
 txt('charging',(s.valid&32?['未充电','预充','充电中','充电完成'][s.charge]:'充电状态未知')+(s.valid&512?' · '+s.charge_ma+' mA':''))
 txt('qi','无线充电输出　'+(s.valid&1024?s.qi_active?'有负载':'空闲':'检测中')+(s.valid&128?' · '+s.qi_current_ma+' mA':''))
 txt('time',hm(s.clock_minute));if(!edit)$('alarm').value=hm(s.alarm_minute);txt('enable',s.alarm_enabled?'停用闹钟':'启用闹钟');show('ring',s.alarm_ringing||s.alarm_snoozed)
 }catch(e){txt('net',key?'连接中…':'等待连接');$('net').className='';if(!key)txt('hint',e.message)}finally{polling=false}}
setInterval(refresh,500);refresh()
</script></html>)PAGE";
