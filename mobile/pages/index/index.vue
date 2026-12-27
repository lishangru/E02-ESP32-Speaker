<template>
<view class="app">
  <view class="topline"><view><text class="eyebrow">NUAA SPEAKER</text><text class="title">圆屏控制中心</text></view><text class="status" :class="{'status-on': state && state.online}">{{ state && state.online ? '设备在线' : '设备未连接' }}</text></view>
  <round-screen ref="screen" :state="state" @control="control" />
  <view v-if="state && state.online && state.alarm_snoozed" class="snooze-notice"><text>闹钟已贪睡，5 分钟后再次响铃</text><text class="snooze-stop" @tap="command('alarm_stop')">结束本次</text></view>
  <view class="under-screen"><text>点击圆屏操作 · 60 秒无操作自动熄屏</text><text>熄屏后轻触圆屏唤醒</text></view>
  <view class="connection">
    <view class="connection-heading"><text>设备连接</text><text class="connection-sub">{{ device ? device.name : '先连接音箱热点' }}</text></view>
    <text class="hint">手机连接 Wi-Fi：NUAA-Speaker-Direct，密码 E02-demo-2026</text>
    <view class="fields"><input v-model.trim="host" placeholder="设备地址" placeholder-class="placeholder" /><input v-model="key" password placeholder="热点密码" placeholder-class="placeholder" /></view>
    <view class="buttons"><button class="primary" @click="discover" :disabled="connecting">{{ connecting ? '连接中…' : device ? '重新连接' : '发现并连接' }}</button><button @click="disconnect">断开</button></view>
    <view v-if="state && state.online" class="buttons secondary-actions"><button @click="openBluetooth">进入蓝牙模式</button><button @click="syncClock">同步手机时间</button><button @click="editClock">设置时间</button></view>
    <text v-if="error" class="error">{{ error }}</text>
    <text class="hint footnote">热点无互联网时请保持连接。主控负责闹钟；App 在后台或断网时不保证弹出通知。</text>
  </view>
</view>
</template>
<script>
import RoundScreen from '../../components/RoundScreen.vue'
export default {
 components:{RoundScreen},
 data(){return {host:'192.168.4.1',key:'E02-demo-2026',device:null,state:null,error:'',connecting:false,timer:null,polling:false,generation:0}},
 onUnload(){this.disconnect()},onHide(){this.stopPolling()},onShow(){if(this.device && this.key){this.poll();this.startPolling()}},
 methods:{
  request(path,method='GET',data){return new Promise((resolve,reject)=>{uni.request({url:'http://'+this.host+path,method,data,timeout:3500,header:{'X-Speaker-Key':this.key,'Content-Type':'application/json'},success:r=>r.statusCode>=200&&r.statusCode<300?resolve(r.data):reject(new Error(r.statusCode===401?'密码不正确':r.statusCode===409?'设备忙或该功能暂不可用':'设备返回错误 '+r.statusCode)),fail:()=>reject(new Error('无法连接设备，请检查 Wi-Fi 和地址'))})})},
  async discover(){if(!/^(?:\d{1,3}\.){3}\d{1,3}$/.test(this.host)||this.host.split('.').some(n=>Number(n)>255)){this.error='请输入有效的 IPv4 地址';return}if(!this.key){this.error='请输入设备热点密码';return}this.stopPolling();this.state=null;this.device=null;this.error='';this.connecting=true;const g=++this.generation;try{const d=await this.request('/api/device');if(d.protocol!==1)throw new Error('设备协议版本不兼容');const s=await this.request('/api/state');if(g!==this.generation)return;this.device=d;this.state=s;this.startPolling()}catch(e){if(g===this.generation)this.error=e.message}finally{if(g===this.generation)this.connecting=false}},
  startPolling(){this.stopPolling();this.timer=setInterval(()=>this.poll(),2000)},stopPolling(){if(this.timer)clearInterval(this.timer);this.timer=null},
  async poll(){if(this.polling||!this.device)return;this.polling=true;const g=this.generation;try{const s=await this.request('/api/state');if(g===this.generation){this.state=s;this.error=''}}catch(e){if(g===this.generation){this.error=e.message;if(this.state)this.state.online=false}}finally{this.polling=false}},
  disconnect(){this.generation++;this.stopPolling();this.device=null;this.state=null;this.connecting=false;this.error=''},
  async command(op,value,datetime){if(!this.state||!this.state.online){uni.showToast({title:'音箱未连接',icon:'none'});return false}const data={op};if(value!==undefined)data.value=value;if(datetime!==undefined)data.datetime=datetime;try{await this.request('/api/command','POST',data);setTimeout(()=>this.poll(),350);return true}catch(e){uni.showToast({title:e.message,icon:'none'});return false}},
  async control(request){const ok=await this.command(request.op,request.value,request.datetime);if(request.op==='lamp' && this.$refs.screen)this.$refs.screen.lampRequestFinished(ok);if(ok && request.after && this.$refs.screen)this.$refs.screen.completeAction(request.after)},
  syncClock(){const d=new Date(),p=n=>String(n).padStart(2,'0');this.command('clock_sync',undefined,d.getFullYear()+'-'+p(d.getMonth()+1)+'-'+p(d.getDate())+' '+p(d.getHours())+':'+p(d.getMinutes())+':'+p(d.getSeconds()))},
  editClock(){if(this.$refs.screen)this.$refs.screen.editTime('clockEdit')},
  async openBluetooth(){if(!this.state.bluetooth_enabled && !(await this.command('bluetooth',1)))return;if(this.$refs.screen)this.$refs.screen.completeAction('playback')}
 }
}
</script>
<style>
.fields input{height:76rpx;line-height:1.4}
page{background:#171310;color:#ffebd2}.app{padding:30rpx 28rpx 70rpx}.topline{display:flex;justify-content:space-between;align-items:center;margin:6rpx 4rpx 30rpx}.eyebrow{display:block;font-size:19rpx;letter-spacing:4rpx;color:#b19b89}.title{display:block;font-size:35rpx;font-weight:700;margin-top:8rpx}.status{font-size:22rpx;color:#b9a697;background:#302821;padding:10rpx 18rpx;border-radius:40rpx}.status-on{background:#284439;color:#a7dfba}.under-screen{text-align:center;color:#9c8d7f;font-size:22rpx;line-height:1.6;margin:25rpx 0 36rpx}.under-screen text{display:block}.connection{background:#251f1a;border:1px solid #3b3028;border-radius:24rpx;padding:28rpx}.connection-heading{display:flex;justify-content:space-between;align-items:center;font-size:29rpx;font-weight:700}.connection-sub{font-size:22rpx;font-weight:400;color:#b8a697}.hint{display:block;font-size:23rpx;color:#b8a697;line-height:1.6;margin-top:16rpx}.footnote{font-size:21rpx}.fields{display:flex;gap:12rpx;margin-top:18rpx}.fields input{box-sizing:border-box;min-width:0;width:50%;background:#171310;border:1px solid #493b30;border-radius:12rpx;padding:16rpx;color:#ffebd2;font-size:25rpx}.placeholder{color:#7f7165}.buttons{display:flex;gap:12rpx;margin-top:16rpx}.buttons button{flex:1;min-width:0;margin:0;border-radius:12rpx;background:#49372c;color:#ffebd2;font-size:25rpx;line-height:2.8}.buttons button::after{border:0}.buttons button.primary{background:#ffc77e;color:#2b211c}.secondary-actions button{font-size:23rpx}.error{display:block;color:#ffa999;font-size:23rpx;margin-top:16rpx}.snooze-notice{display:flex;justify-content:space-between;align-items:center;background:#49372c;color:#ffebd2;border-radius:14rpx;padding:18rpx 22rpx;margin-top:24rpx;font-size:23rpx}.snooze-stop{color:#ffc77e;font-weight:700;padding-left:10rpx}
</style>
