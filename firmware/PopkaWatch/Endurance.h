#pragma once
// Frame task owns the counters. Only the main loop writes the SD card.
struct Endurance {
 int pct=-1,initial=-1,last=-1;
 bool usb=false,charging=false,active=false,lit=false;
 uint32_t prev=0,sample=0,logged=0;
 uint64_t elapsed=0,screen=0;
 uint64_t twiceMaMs=0,covered=0;
 uint32_t lastMs=0;
 int prevMa=0;
 uint64_t twiceUwMs=0;
 int prevMv=0;
 uint64_t lastDischarge=0,lastLit=0;
 bool valid=false;
 double used()const{return twiceMaMs/7200000.0;}
 void integrate(const HaloBattery &b){
  uint32_t delta=b.sampleMs-lastMs;
  bool good=b.ok&&b.present&&b.currentValid;
  int ma=good&&b.currentMa<0?-int(b.currentMa):0;
  if(valid&&good&&delta<=5000&&b.currentMa < -1){
   twiceMaMs+=uint64_t(prevMa+ma)*delta;
   twiceUwMs+=uint64_t(prevMa*prevMv+ma*int(b.mv))*delta;
   covered+=delta;
  }
  // A failed read breaks coverage. Never add guessed charge across it.
  valid=good&&b.currentMa < -1;prevMa=ma;prevMv=b.mv;lastMs=b.sampleMs;
 }
};
static Endurance endurance;
static HaloBattery gaugeView;
struct PowerRow {uint32_t at,seconds,lit;int pct,mv,ma,design;uint64_t total,covered;const char *event;};
static QueueHandle_t powerQueue=nullptr;
static volatile int powerLogState=0;
static void powerRecord(const char *event,int mv){
 auto &e=endurance;
 if(!bike_sd_ok || !powerQueue){powerLogState=-1;return;}
 PowerRow row={millis(),uint32_t(e.elapsed/1000),uint32_t(e.screen/1000),e.last,mv,gaugeView.currentValid?int(gaugeView.currentMa):-32768,int(gaugeView.designMah),e.twiceMaMs,e.covered,event};
 if(xQueueSend(powerQueue,&row,0)!=pdTRUE)powerLogState=-1;
}
static void powerWriteLog(){
 PowerRow row;
 if(!powerQueue||xQueueReceive(powerQueue,&row,0)!=pdTRUE)return;
 File file=SD_MMC.open("/bike/power_v2.csv",FILE_APPEND);
 if(!file){powerLogState=-1;return;}
 bool ok=true;
 if(!file.size())ok=file.println("uptime_ms,event,elapsed_s,screen_s,percent,mV,current_mA,design_mAh,used_mAh,covered_ms")>0;
 char line[160],volts[12]={};
 if(row.mv>0)snprintf(volts,sizeof volts,"%d",row.mv);
 char amps[12]={};if(row.ma!=-32768)snprintf(amps,sizeof amps,"%d",row.ma);
 int n=snprintf(line,sizeof line,"%u,%s,%u,%u,%d,%s,%s,%d,%.5f,%llu\n",row.at,row.event,row.seconds,row.lit,row.pct,volts,amps,row.design,row.total/7200000.0,(unsigned long long)row.covered);
 ok=ok&&n>0&&n<int(sizeof line)&&file.write((const uint8_t*)line,n)==size_t(n);
 file.flush();ok=ok&&!file.getWriteError();file.close();
 powerLogState=ok?1:-1;
}
static void enduranceTick(){
 auto &e=endurance;
 uint32_t now=millis(),dt=now-e.prev;e.prev=now;
 if(e.active){e.elapsed+=dt;if(e.lit)e.screen+=dt;}
 e.lit=!bike_display_blank && pw_mode!=PW_DARK;
 if(now-e.sample<1000)return;
 e.sample=now;
 HaloBattery b=halo_battery();
 static uint32_t seen=0;
 static int streak=0,absent=0;
 bool fresh=b.sampleMs!=seen;
 uint32_t seenBefore=seen;seen=b.sampleMs;gaugeView=b;
 if(fresh){
  if(seenBefore && uint32_t(b.sampleMs-seenBefore)>5000){streak=0;absent=0;}
  absent=(b.ok&&!b.present)?min(absent+1,5):0;
  if(e.active){
   e.integrate(b);
   if(b.currentValid&&b.currentMa < -1){
    e.lastDischarge=e.elapsed;e.lastLit=e.screen;
   }
  }
  if(!b.currentValid)streak=0;
  else if(b.currentMa < -5)streak=streak<0?max(-3,streak-1):-1;
  else if(b.currentMa >= -1)streak=streak>0?min(3,streak+1):1;
  else streak=0;
 }
 int pct=b.ok&&b.present&&b.percent>=0&&b.percent<=100?b.percent:-1;
 bool changed=pct!=e.pct||e.charging!=(b.ok&&b.usb&&b.charging)||e.usb!=(b.ok&&b.usb);
 e.pct=pct;e.usb=b.ok&&b.usb;e.charging=e.usb&&b.charging;
 if(fresh&&b.ok&&(streak>=3||absent>=5)){
  if(e.active){
   // End at the last discharge observation, excluding only a short confirmation window.
   if(b.present&&e.elapsed-e.lastDischarge<=8500&&e.elapsed-e.lastDischarge<=uint32_t(now-e.logged)){
    e.elapsed=e.lastDischarge;e.screen=e.lastLit;
   }
   powerRecord(b.present?"stop":"removed",b.mv);e.active=false;changed=true;
  }
 }else if(e.active||(fresh&&b.ok&&b.present&&streak<=-3)){
  if(!e.active){
   e.twiceUwMs=0;e.lastDischarge=e.lastLit=0;
   e.twiceMaMs=e.covered=0;e.valid=false;e.integrate(b);
   e.initial=e.last=pct;e.elapsed=e.screen=0;e.active=true;e.logged=now;
   powerRecord("start",b.mv);changed=true;
  }else{
   e.last=pct;
   if(streak<=0&&now-e.logged>=10000){if(now-b.sampleMs>5000)gaugeView.currentValid=false;powerRecord("sample",gaugeView.currentValid?b.mv:0);e.logged=now;}
  }
 }
 if(!bike_display_blank && pw_mode!=PW_DARK){
  if(changed)bike_redraw();
  else if(rideMenu==ENERGY && (sub!=1||fresh))halo_damage(55,96,410,375);
 }
}
