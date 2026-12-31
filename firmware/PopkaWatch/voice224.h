#pragma once
struct VoiceConfig {uint8_t enabled=1,volume=5,level=1,nav=1,ride=1,link=1,km=5;};
static VoiceConfig vc;
static uint8_t* clips224;
static uint32_t clipIndex[35];
static int voiceState;
static QueueHandle_t voiceQueue;
struct Phrase224{
 uint8_t count=0,ids[24]={};
 void add(int id){if(count<24 && id>=0 && id<34)ids[count++]=id;}
 void number(int n){
  bool zero=false,started=false;
  for(int i=3,d=1000;i>=0;--i,d/=10){
   int a=n/d%10;
   if(!a){zero=started;continue;}
   if(zero)add(21);
   if(!(a==1 && i==1 && !started))add(21+a);
   if(i)add(30+i);
   started=true;zero=false;
  }
 }
};
// Only the Halo I2S task consumes PCM. Never access the card in its callback.
static int voiceFill(int16_t* dst,int n){
 static Phrase224 p;
 static int next;
 static uint32_t offset,end;
 if(offset>=end){
  if(next>=p.count){
   if(xQueueReceive(voiceQueue,&p,0)!=pdTRUE)return 0;
   next=0;
  }
  int id=p.ids[next++];
  offset=clipIndex[id];end=clipIndex[id+1];
 }
 int count=min(n,int((end-offset)/2));
 memcpy(dst,clips224+offset,count*2);offset+=count*2;return count;
}
static bool voiceOpen(){
 if(voiceState)return voiceState==1;
 voiceState=-1;
 if(!bike_sd_ok)return false;
 File file=SD_MMC.open("/VOICE.BIN",FILE_READ);
 uint8_t head[144];
 if(!file || file.size()>1600000 || file.read(head,144)!=144 || memcmp(head,"V224",4))return false;
 memcpy(clipIndex,head+4,140);
 if(clipIndex[0]!=144 || clipIndex[34]!=file.size())return false;
 for(int i=1;i<=34;i++)if((clipIndex[i]&1)||clipIndex[i]<=clipIndex[i-1])return false;
 clips224=(uint8_t*)ps_malloc(file.size());
 if(!clips224 || file.read(clips224+144,file.size()-144)!=file.size()-144){
  free(clips224);clips224=nullptr;return false;
 }
 voiceQueue=xQueueCreate(3,sizeof(Phrase224));
 if(!voiceQueue || !halo_audio_begin(voiceFill,16000)){free(clips224);clips224=nullptr;voiceState=-2;return false;}
 voiceState=1;return true;
}
static void voiceSay(int id,int tail=-1,int km=0,int avg=0){
 if(id && (!vc.enabled || voiceOutput!=1))return;
 if(!voiceOpen())return;
 halo_audio_volume(25+vc.volume*5);
 Phrase224 p;p.add(id);p.add(tail);
 if(id==17){
  p.number(km);p.add(18);
  if(vc.level==3 && avg>0){p.add(19);p.number(avg);p.add(18);}
 }
 if(id<=11)xQueueReset(voiceQueue);
 xQueueSend(voiceQueue,&p,0);
}
static void voiceRide(int id,int km=0){
 int avg=bike_moving_ms?min(254,int(bike_dist_m*3600/bike_moving_ms+.5)):0;
 if(voiceOutput==2 && bh.connected){
  uint8_t m[]={0x96,(uint8_t)id,(uint8_t)km,(uint8_t)(km>>8),(uint8_t)avg};bh_notify(m,5);
 }else if(vc.ride)voiceSay(id,-1,km,avg);
}
static void voiceTick(){
 static bool loaded,linked,seen,running,paused,lost,arrived;
 static int lastKm,action,band=999,turn=-1;
 static uint32_t tick;
 if(millis()-tick<150)return;tick=millis();
 if(!loaded && bh_prefs_open){
  loaded=true;bh_prefs.getBytes("voice224",&vc,sizeof vc);
  if(vc.volume<1||vc.volume>9||vc.level<1||vc.level>3)vc=VoiceConfig{};
 }
 if(linked!=bh.connected){
  linked=bh.connected;
  if(seen && vc.link)voiceSay(linked?16:15);
  seen=true;
 }
 if(running!=bike_recording){
  running=bike_recording;paused=false;lastKm=0;voiceRide(running?12:20);
 }
 if(running && !trackPending){
  if(paused!=bike_paused){paused=bike_paused;voiceRide(paused?13:14);}
  int step=voiceOutput==2?phoneKm:vc.km;
  if(step && !paused){
   int km=int(bike_dist_m/1000)/step*step;
   if(km>lastKm){lastKm=km;voiceRide(17,km);}
  }
 }
 static bool simActive=false,simPaused=false;
 bool sim=bikehud_nav_fresh() && (bh.flags&BH_FLAG_SIM);
 if(simActive!=sim){
   simActive=sim;simPaused=false;action=0;band=999;turn=-1;arrived=lost=false;
   if(sim && vc.ride)voiceSay(12);
 }
 if(sim && demoPaused!=simPaused){
   simPaused=demoPaused;
   if(vc.ride)voiceSay(simPaused?13:14);
 }
 if(!bikehud_nav_fresh() || (running && bike_paused) || (sim && simPaused))return;
 if(!(bh.flags&BH_FLAG_ROUTE) && !bh_lost_route()){turn=-1;arrived=lost=false;return;}
 if(!vc.nav||voiceOutput!=1||!vc.enabled)return;
 if(bh_lost_route()){if(!lost)voiceSay(11);lost=true;return;}
 lost=false;
 if(bh_at_goal()){if(!arrived)voiceSay(7);arrived=true;return;}
 arrived=false;
 int m=bh.maneuver,d=bh.dist_turn_m,at=int(bh.remain_m)-d;
 if(m<2 || m>6 || d<0){if(m==1 && vc.level==3 && action!=1)voiceSay(1);action=m;return;}
 if(action!=m || abs(at-turn)>30){action=m;turn=at;band=999;}
 int b=d<=12?10:d<=50?50:d<=200 && vc.level>=2?200:999;
 if(b<band){band=b;voiceSay(b==200?8:b==50?9:10,m);}
}
