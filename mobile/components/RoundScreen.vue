<template>
  <view class="round" :style="screenStyle" @touchstart="activity">
    <view class="power-ring" :style="powerRingStyle"><view class="power-inner"></view></view>
    <view class="page-layer" :class="{'page-visible': pageVisible}">
      <template v-if="page==='home'">
        <view class="clock" :style="box(13,102,440,130)" @tap="go('alarm')">{{ clockTime }}</view>
        <view class="home-power" :style="box(43,225,380,40)">{{ homePower }}</view>
        <view class="circle-button" :style="box(80,278,140,140)" @tap="go('lamp')"><text class="button-icon" :class="{'amber-text': lampLevel>0}">✦</text><text class="button-label">夜灯</text></view>
        <view class="circle-button" :class="{'primary': bluetoothEnabled}" :style="box(246,278,140,140)" @tap="toggleBluetooth"><text class="button-icon">ᛒ</text><text class="button-label">{{ bluetoothLabel }}</text></view>
      </template>
      <template v-else>
        <view class="header-back circle-button" :style="box(54,61,88,88)" @tap="back">‹</view>
        <view class="page-title" :style="box(143,61,220,52)">{{ pageTitle }}</view>
      </template>
      <template v-if="page==='lamp'">
        <view class="dial-ring" :style="dial(92,116,282,282,270,lampLevel/3)"><view class="dial-inner"></view></view>
        <view class="lamp-center" :style="box(93,117,280,280)" @tap="cycleLamp"><text class="lamp-name">{{ (valid&4096) ? ['关','弱','中','强'][lampLevel] : '--' }}</text><text class="lamp-pct">{{ lampPending>=0 ? '正在切换' : (valid&4096) ? ['0%','30%','60%','100%'][lampLevel] : '状态不可用' }}</text></view>
      </template>
      <template v-if="page==='playback'">
        <view class="song-window" :style="box(83,108,300,32)"><view class="song-text" :class="{'scrolling': songLong}">{{ songTitle }}</view></view>
        <view class="circle-button simple-icon" :style="box(50,180,64,64)" @tap="send('previous')">◀|</view>
        <view class="circle-button simple-icon" :style="box(352,180,64,64)" @tap="send('next')">|▶</view>
        <view class="dial-ring" :style="dial(134,136,198,198,210,volume/100)"><view class="dial-inner"></view></view>
        <view class="volume-value" :style="box(143,188,180,75)">{{ volumeKnown ? volume : '--' }}</view><view class="dial-caption" :style="box(163,265,140,35)">音量</view>
        <view class="circle-button simple-icon" :style="box(77,330,88,88)" @tap="volumeStep(-1)">−</view>
        <view class="circle-button primary simple-icon" :style="box(181,322,104,104)" @tap="send(playing?'pause':'play')">{{ playing ? 'Ⅱ' : '▶' }}</view>
        <view class="circle-button simple-icon" :style="box(301,330,88,88)" @tap="volumeStep(1)">＋</view>
      </template>
      <template v-if="page==='alarm'">
        <view class="clock alarm-time" :style="box(13,144,440,120)">{{ alarmTime }}</view><view class="alarm-caption" :style="box(90,263,286,40)">{{ alarmEnabled ? '每天 · 已开启' : '闹铃已关闭' }}</view>
        <view class="circle-button" :class="{'primary':alarmEnabled}" :style="box(87,305,128,128)" @tap="send('alarm_enable',alarmEnabled?0:1)"><text class="button-icon">♬</text><text class="button-label">{{ alarmEnabled ? '关闭' : '开启' }}</text></view>
        <view class="circle-button" :style="box(251,305,128,128)" @tap="editTime('alarmEdit')"><text class="button-icon">⚙</text><text class="button-label">设置</text></view>
      </template>
      <template v-if="page==='alarmEdit' || page==='clockEdit'">
        <view class="editor-field" :class="{'selected': editPart===0}" :style="box(30,150,188,120)" @tap="editPart=0">{{ two(draftHour) }}</view>
        <view class="editor-colon" :style="box(218,150,30,120)">:</view>
        <view class="editor-field" :class="{'selected': editPart===1}" :style="box(248,150,188,120)" @tap="editPart=1">{{ two(draftMinute) }}</view>
        <view class="editor-hint" :style="box(53,276,360,34)">{{ editPart ? '调整分钟' : '调整小时' }}</view>
        <view class="circle-button simple-icon" :style="box(77,320,88,88)" @tap="stepTime(-1)">−</view><view class="circle-button primary action-label" :style="box(181,312,104,104)" @tap="saveTime">保存</view><view class="circle-button simple-icon" :style="box(301,320,88,88)" @tap="stepTime(1)">＋</view>
      </template>
    </view>
    <view v-if="transient && !ringing && !asleep" class="transient" :class="{'transient-exit': transientExiting}">
      <template v-if="transient==='charge'">
        <view class="charge-disc" :style="box(133,115,200,200)"><text class="charge-bolt">ϟ</text></view>
        <view class="charge-bubble bubble-one"></view><view class="charge-bubble bubble-two"></view><view class="charge-bubble bubble-three"></view>
      </template>
      <template v-else-if="transient==='qi'">
        <view class="wireless-wave wave-one"></view><view class="wireless-wave wave-two"></view><view class="wireless-wave wave-three"></view>
        <view class="phone-outline"><view class="phone-speaker"></view><view class="phone-home"></view></view>
      </template>
      <view v-else class="transient-bluetooth" :style="box(153,130,160,150)">ᛒ</view>
      <view class="transient-label" :style="box(58,330,350,55)">{{ transient==='bt' ? '蓝牙已连接' : transient==='qi' ? '正在无线充电' : '正在充电' }}</view>
    </view>
    <view v-if="ringing && !asleep" class="alarm-overlay">
      <view class="alarm-ring-clock" :style="box(40,143,386,96)">{{ alarmTime }}</view><view class="alarm-ring-caption" :style="box(83,250,300,48)">闹钟时间到</view>
      <view class="circle-button alarm-action" :style="box(80,298,140,140)" @tap="send('alarm_snooze')">贪睡</view><view class="circle-button primary alarm-action" :style="box(246,298,140,140)" @tap="send('alarm_stop')">关闭</view>
    </view>
    <view v-if="asleep" class="sleep-overlay" @tap.stop="wake"></view>
  </view>
</template>
<script>
export default {
  props:{state:{type:Object,default:null}},
  data(){return {size:340,page:'home',pageVisible:true,asleep:false,lastActivity:Date.now(),tickTimer:null,transitionTimer:null,transientTimer:null,transientFadeTimer:null,lampTimer:null,lampPending:-1,lampAccepted:false,transient:'',transientExiting:false,notifications:[],previous:null,editPart:0,draftHour:0,draftMinute:0,nextPreset:0}},
  computed:{
    screenStyle(){return {width:this.size+'px',height:this.size+'px',fontSize:(this.size/466)+'px'}},
    online(){return !!(this.state && this.state.online)},
    ringing(){return this.online && !!this.state.alarm_ringing},
    valid(){return this.online ? this.state.valid||0 : 0},
    lampLevel(){return (this.valid&4096) && this.state.lamp>=0 && this.state.lamp<=3 ? this.state.lamp : 0},
    volumeKnown(){return !!(this.valid&2)},volume(){return this.volumeKnown ? Math.round(this.state.volume*100/127):0},playing(){return !!((this.valid&1) && this.state.playing)},
    connected(){return !!((this.valid&1) && this.state.connected)},
    bluetoothEnabled(){return !!(this.online && this.state.bluetooth_enabled)},bluetoothLabel(){return !this.online?'蓝牙':this.bluetoothEnabled?'蓝牙开':'蓝牙关'},
    fm(){return (this.valid&4) && this.state.fm_frequency ? (this.state.fm_frequency/10).toFixed(1):'--.-'},fmBusy(){return !!(this.online && this.state.fm_busy)},
    presets(){return this.state && Array.isArray(this.state.presets) && this.state.presets.length===3 ? this.state.presets : [0,0,0]},
    songTitle(){return (this.state && this.state.title) || '蓝牙音频'},songLong(){return this.songTitle.length>12},
    clockTime(){return this.formatTime(this.online ? this.state.clock_minute : -1)},alarmTime(){return this.formatTime(this.online ? this.state.alarm_minute : -1)},alarmEnabled(){return !!(this.online && this.state.alarm_enabled)},
    charging(){return !!((this.valid&32) && (this.valid&2048) && this.state.input_present && (this.state.charge===1 || this.state.charge===2))},
    full(){return !!((this.valid&32) && (this.valid&2048) && this.state.input_present && this.state.charge===3)},
    wireless(){return !!((this.valid&1024) && this.state.qi_active)},
    battery(){if(this.full)return 100;if(!(this.valid&16) || this.state.battery_percent<0)return -1;return Math.max(0,Math.min(this.charging?99:100,this.state.battery_percent))},
    homePower(){return '电量 '+(this.battery<0?'--':this.battery)+'%'+(this.charging?' · 正在充电':this.full?' · 已充满':'')+(this.wireless?' · 正在无线充电':'')},
    powerRingStyle(){const p=this.battery<0?0:this.battery;const c=this.full?'#40d47e':this.charging?'#4a9dff':p<=20?'#ff9d37':'#ffebd2';return {background:'conic-gradient('+c+' 0% '+p+'%, #302720 '+p+'% 100%)'}},
    pageTitle(){return {lamp:'夜灯',playback:'蓝牙音频',alarm:'闹铃',alarmEdit:'设置闹铃',clockEdit:'设置时间'}[this.page]||''}
  },
  watch:{state:{deep:true,handler(s){
    if(!s || !s.online){this.previous=null;this.clearLampPending();return}
    if(this.lampAccepted && (s.valid&4096) && s.lamp===this.lampPending)this.clearLampPending();
    const current={connected:!!((s.valid&1)&&s.connected),input:(s.valid&2048)?!!s.input_present:null,qi:(s.valid&1024)?!!s.qi_active:null,ringing:!!s.alarm_ringing};
    if(current.ringing && (!this.previous || !this.previous.ringing)){this.clearTransient();this.wake()}
    if(!current.ringing){
      if(current.connected && (!this.previous || !this.previous.connected) && s.bluetooth_enabled)this.enqueue('bt');
      if(this.previous && this.previous.input===false && current.input===true)this.enqueue('charge');
      if(this.previous && this.previous.qi===false && current.qi===true)this.enqueue('qi');
    }
    this.previous=current;
  }}},
  mounted(){try{const info=uni.getSystemInfoSync();this.size=Math.max(220,Math.min(466,info.windowWidth-32))}catch(e){};this.tickTimer=setInterval(()=>this.tick(),500)},
  beforeDestroy(){[this.tickTimer,this.transitionTimer,this.transientTimer,this.transientFadeTimer,this.lampTimer].forEach(clearTimeout)},
  methods:{
    box(x,y,w,h){return {left:(x/466*100)+'%',top:(y/466*100)+'%',width:(w/466*100)+'%',height:(h/466*100)+'%'}},
    dial(x,y,w,h,sweep,value){return {...this.box(x,y,w,h),background:'conic-gradient(from 225deg, #ffc77e 0deg '+Math.max(0,Math.min(sweep,sweep*value))+'deg, #2b211c '+Math.max(0,Math.min(sweep,sweep*value))+'deg '+sweep+'deg, transparent '+sweep+'deg 360deg)'}},
    formatTime(n){return Number.isInteger(n)&&n>=0&&n<1440?this.two(Math.floor(n/60))+':'+this.two(n%60):'--:--'},two(n){return String(n).padStart(2,'0')},
    tick(){if(!this.asleep && !this.ringing && Date.now()-this.lastActivity>=60000){this.asleep=true;this.clearTransient()}},activity(){if(!this.asleep)this.lastActivity=Date.now()},wake(){this.asleep=false;this.lastActivity=Date.now()},
    go(page){if(this.ringing)return;this.activity();clearTimeout(this.transitionTimer);this.pageVisible=false;this.transitionTimer=setTimeout(()=>{this.page=page;this.pageVisible=true},180)},
    completeAction(page){if(page==='advancePreset'){this.nextPreset=(this.nextPreset+1)%3;return}if(page)this.go(page)},back(){this.go(this.page==='alarmEdit'?'alarm':'home')},
    emit(op,value,after,datetime){if(!this.online){uni.showToast({title:'请先连接音箱',icon:'none'});return}this.$emit('control',{op,value,after,datetime})},send(op,value){this.emit(op,value)},
    toggleBluetooth(){if(!this.online){uni.showToast({title:'请先连接音箱',icon:'none'});return}this.emit('bluetooth',this.bluetoothEnabled?0:1)},
    cycleLamp(){if(!(this.valid&4096)){uni.showToast({title:'夜灯状态不可用',icon:'none'});return}if(this.lampPending>=0)return;this.lampPending=(this.lampLevel+1)%4;this.lampAccepted=false;this.send('lamp',this.lampPending)},
    clearLampPending(){clearTimeout(this.lampTimer);this.lampPending=-1;this.lampAccepted=false},
    lampRequestFinished(ok){if(!ok){this.clearLampPending();return}this.lampAccepted=true;if((this.valid&4096) && this.state.lamp===this.lampPending){this.clearLampPending();return}this.lampTimer=setTimeout(()=>{this.clearLampPending();uni.showToast({title:'夜灯状态更新超时',icon:'none'})},5000)},
    volumeStep(step){if(!this.volumeKnown)return;this.send('volume',Math.max(0,Math.min(127,this.state.volume+step*2)))},
    seek(up){if(this.fmBusy||!(this.valid&4))return;this.send('fm_seek',up)},scan(){if(!this.fmBusy)this.send('fm_scan')},
    selectPreset(i){if(this.presets[i])this.send('preset_select',i);else uni.showToast({title:'此电台位尚未保存',icon:'none'})},savePreset(){if(!(this.valid&4)||this.fmBusy)return;const empty=this.presets.findIndex(p=>!p);this.nextPreset=empty>=0?empty:this.nextPreset;this.emit('preset_save',this.nextPreset,'advancePreset')},
    editTime(page){let m=page==='alarmEdit'?this.state&&this.state.alarm_minute:this.state&&this.state.clock_minute;if(!Number.isInteger(m)||m<0||m>=1440)m=0;this.draftHour=Math.floor(m/60);this.draftMinute=m%60;this.editPart=0;this.go(page)},
    stepTime(n){if(this.editPart)this.draftMinute=(this.draftMinute+n+60)%60;else this.draftHour=(this.draftHour+n+24)%24},
    saveTime(){this.emit(this.page==='alarmEdit'?'alarm_set':'clock_set',this.draftHour*60+this.draftMinute,this.page==='alarmEdit'?'alarm':'home')},
    enqueue(kind){if(this.ringing)return;if(this.transient || this.notifications.length){if(!this.notifications.includes(kind))this.notifications.push(kind);return}this.showTransient(kind)},
    showTransient(kind){this.wake();this.transient=kind;this.transientExiting=false;const duration=kind==='bt'?1800:3000;this.transientFadeTimer=setTimeout(()=>{this.transientExiting=true},duration-350);this.transientTimer=setTimeout(()=>{this.transient='';this.transientExiting=false;if(kind==='bt' && this.connected && this.bluetoothEnabled && !this.ringing)this.go('playback');const next=this.notifications.shift();if(next && !this.ringing)this.showTransient(next)},duration)},
    clearTransient(){clearTimeout(this.transientTimer);clearTimeout(this.transientFadeTimer);this.transient='';this.transientExiting=false;this.notifications=[]}
  }
}
</script>
<style>
.charge-disc{position:absolute;border-radius:50%;background:#ffc77e;display:flex;align-items:center;justify-content:center}.charge-bolt{font-size:128em;color:#2b211c;line-height:1}.charge-bubble{position:absolute;background:#ffc77e;border-radius:50%;animation:bubbleRise 2.4s ease-in infinite}.bubble-one{width:7%;height:7%;left:39%;animation-delay:0s}.bubble-two{width:4.5%;height:4.5%;left:56%;animation-delay:-.8s}.bubble-three{width:5.5%;height:5.5%;left:48%;animation-delay:-1.6s}@keyframes bubbleRise{0%{top:76%;transform:scale(0);opacity:0}20%{transform:scale(1);opacity:1}85%{opacity:1}100%{top:58%;transform:scale(.2);opacity:0}}.wireless-wave{position:absolute;left:21.67%;top:23.39%;width:56.66%;height:56.66%;border:7em solid #ffc77e;border-radius:50%;box-sizing:border-box;animation:waveOut 3.6s linear infinite}.wave-two{animation-delay:-1.2s}.wave-three{animation-delay:-2.4s}@keyframes waveOut{0%{transform:scale(.66);opacity:0}50%{opacity:.7}100%{transform:scale(1);opacity:0}}.phone-outline{position:absolute;left:39%;top:35%;width:22%;height:32%;border:9em solid #ffebd2;border-radius:22em;box-sizing:border-box}.phone-speaker{position:absolute;top:8%;left:32%;width:36%;height:5%;border-radius:3em;background:#ffebd2}.phone-home{position:absolute;bottom:6%;left:43%;width:14%;height:8%;border-radius:50%;background:#ffebd2}.transient-bluetooth{position:absolute;text-align:center;font-size:128em;color:#ffc77e;line-height:1}
.round{position:relative;border-radius:50%;background:#000;overflow:hidden;color:#ffebd2;margin:0 auto;flex-shrink:0;font-family:Arial,'Noto Sans SC',sans-serif}.power-ring{position:absolute;inset:1.07%;border-radius:50%;transition:background .6s}.power-inner{position:absolute;inset:1.55%;border-radius:50%;background:#000}.page-layer{position:absolute;inset:0;opacity:0;transition:opacity .18s}.page-visible{opacity:1}.clock{position:absolute;text-align:center;font-size:140em;font-weight:700;line-height:1;letter-spacing:-.045em;white-space:nowrap}.home-power{position:absolute;text-align:center;font-size:25em;color:#c5af9b;line-height:1.4;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.circle-button{position:absolute;border-radius:50%;background:#2b211c;color:#ffebd2;display:flex;flex-direction:column;align-items:center;justify-content:center;box-sizing:border-box}.circle-button:active{background:#463328}.primary{background:#ffc77e;color:#2b211c}.primary:active{background:#dca45c}.button-icon{font-size:40em;line-height:1}.button-label{font-size:32em;line-height:1.25;margin-top:.25em}.amber-text{color:#ffc77e}.header-back{font-size:70em;font-weight:400;line-height:1;padding-bottom:.1em}.page-title{position:absolute;text-align:center;font-size:40em;line-height:1.2;white-space:nowrap}.dial-ring{position:absolute;border-radius:50%;transition:background .3s}.dial-inner{position:absolute;inset:6.4%;border-radius:50%;background:#000}.lamp-center{position:absolute;display:flex;flex-direction:column;align-items:center;justify-content:center}.lamp-name{font-size:132em;line-height:1.05}.lamp-pct{font-size:28em;color:#c5af9b;margin-top:.45em}.song-window{position:absolute;overflow:hidden;text-align:center;white-space:nowrap}.song-text{display:inline-block;font-size:28em;color:#c5af9b;white-space:nowrap}.song-text.scrolling{animation:marquee 10s linear infinite;padding-left:100%}@keyframes marquee{from{transform:translateX(0)}to{transform:translateX(-100%)}}.simple-icon{font-size:42em;font-weight:700;line-height:1}.volume-value,.radio-frequency{position:absolute;text-align:center;font-size:72em;font-weight:700;line-height:1}.volume-value{font-size:56em}.dial-caption,.radio-caption,.alarm-caption,.editor-hint{position:absolute;text-align:center;font-size:32em;color:#c5af9b}.radio-caption{font-size:28em}.preset{font-size:28em}.preset.empty{opacity:.45}.save-preset{font-size:26em}.action-label{font-size:32em}.alarm-time{font-size:130em}.alarm-caption{color:#ffc77e}.editor-field,.editor-colon{position:absolute;text-align:center;font-size:125em;font-weight:700;line-height:1;border-bottom:.035em solid #2b211c;box-sizing:border-box}.editor-field.selected{color:#ffc77e;border-bottom-color:#ffc77e}.editor-colon{color:#c5af9b;border:0}.editor-hint{font-size:28em}.transient,.alarm-overlay,.sleep-overlay{position:absolute;inset:0;border-radius:50%;background:#000}.transient{display:flex;flex-direction:column;align-items:center;justify-content:center;animation:fadeIn .35s both}.transient-exit{opacity:0;transition:opacity .35s}.transient-art{font-size:128em;line-height:1;color:#ffc77e;animation:pulse 1.4s ease-in-out infinite}.transient-label{position:absolute;text-align:center;font-size:40em;line-height:1.2}@keyframes fadeIn{from{opacity:0}to{opacity:1}}@keyframes pulse{0%,100%{opacity:.65;transform:scale(.94)}50%{opacity:1;transform:scale(1.04)}}.alarm-overlay{animation:fadeIn .35s both}.alarm-ring-clock{position:absolute;text-align:center;font-size:108em;font-weight:700;line-height:1}.alarm-ring-caption{position:absolute;text-align:center;font-size:40em;color:#ffc77e}.alarm-action{font-size:36em}.sleep-overlay{z-index:20}
</style>
