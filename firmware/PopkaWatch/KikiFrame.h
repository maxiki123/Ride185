#pragma once
static int kBattery=-1;
static bool chargeDismissed=false;
static void chargeTouch(){
 static bool swallowing=false;
 if(!bike_active && scene==Kiki::Charge && !bike_display_blank){
  lastInteraction=millis();pw_active_us=esp_timer_get_time();
  if(halo_finger.pressed){chargeDismissed=true;swallowing=true;}
 }
 if(swallowing){
  halo_finger_claim(&chargeDismissed);
  if(!halo_finger.down)swallowing=false;
 }
}
static bool kPopup(){return scene>=Kiki::Lost && scene<=Kiki::Medal;}
static void kikiFrame(){
 using Kiki::Scene;
 static bool first=true,link=false,low=false,off=false;
 static uint32_t since=0,trip=0,noticeAt=0,loadedAt=0;
 static int milestone=0;
 static int cleanFrames=0;
 static Scene notice=Kiki::Count,requested=Kiki::Count;
 static bool splash=false;
 uint32_t now=millis();
 if(first){
  halo_damage(0,0,466,466);
  if(bh_prefs_open)mascot.enabled=bh_prefs.getBool("kiki",true);
  splash=true;first=false;
 }
 const bool home=!bike_active && halo_nav_on_face() && pw_mode==PW_ACTIVE && !pw_locked;
 const bool stats=bike_active&&!reviewMode&&(rideMenu==STATS||(!rideMenu&&bike_page==0));
 HaloBattery b=halo_battery();
 bool valid=b.ok&&b.present&&b.percent>=0&&b.percent<=100;
 bool power=valid&&b.usb&&b.charging;
 bool lost=bike_recording&&!bike_paused&&bh.connected&&bikehud_nav_fresh()&&(bh.flags&BH_FLAG_OFFROUTE);
 int km5=int(bike_dist_m/5000);
 if(!bike_recording||trip!=bike_started_ms){trip=bike_started_ms;milestone=km5;}
 if(notice!=Kiki::Count&&now-noticeAt>=2400)notice=Kiki::Count;
 Scene event=Kiki::Count;
 if(bike_recording&&!bike_paused&&km5>milestone){milestone=km5;event=Kiki::Medal;}
 if(valid&&!power&&b.percent<15&&!low){low=true;event=Kiki::Low;}
 if(valid&&b.percent>=15)low=false;
 if(lost&&!off)event=Kiki::OffRoute;
 if(link&&!bh.connected)event=Kiki::Lost;
 link=bh.connected;off=lost;
 if(event!=Kiki::Count){notice=event;noticeAt=now;}
 if(b.ok&&!b.usb)chargeDismissed=false;
 const bool charging=power&&!chargeDismissed&&!bike_recording;
 if(splash&&requested==Kiki::Boot&&now-since>=2000)splash=false;
 if(bike_active)splash=false;
 Scene next=Kiki::Count;
 if(mascot.enabled&&bike_sd_ok){
  if(splash)next=Kiki::Boot;
  else if(bike_active&&rideMenu==SUMMARY)next=Kiki::Finish;
  else if(stats&&!bike_recording)next=bikehud_nav_fresh()?Kiki::Ride:bh.connected?Kiki::Gps:Kiki::Wait;
  else if(stats&&bike_paused)next=Kiki::Pause;
  else if(home)next=notice!=Kiki::Count?notice:charging?Kiki::Charge:Kiki::Clock;
  else if(bike_active&&!rideMenu&&!reviewMode&&bike_recording)next=notice;
 }else splash=false;
 if(next==Kiki::Charge&&kBattery!=b.percent){kBattery=b.percent;halo_damage(0,0,466,466);}
 if(cleanFrames && next==Kiki::Clock){
  --cleanFrames;
  halo_damage(0,370,465,465);
 }
 if(next==requested&&(next==Kiki::Count||mascot.loaded==int(next)||now-loadedAt<5000))return;
 requested=next;loadedAt=now;scene=Kiki::Count;
 if(next!=Kiki::Count){
  constexpr size_t bytes=336u*336u*2u;
  if(!portrait)portrait=(uint16_t*)heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if(mascot.prepare(SD_MMC,bike_sd_ok,next,portrait,bytes))scene=next;
  if(scene==Kiki::Clock)cleanFrames=2;
  if(next==Kiki::Boot){since=millis();if(scene!=Kiki::Boot)splash=false;}
 }else mascot.loaded=-1;
 halo_damage(0,0,466,466);
}
static void kNotice(int x,int y){
 char s[32];
 if(scene==Kiki::Medal)snprintf(s,sizeof s,"%d km",int(bike_dist_m/5000)*5);
 labelRide(scene==Kiki::Lost?"蓝牙断开":scene==Kiki::Low?"电量低":scene==Kiki::OffRoute?"偏离路线":s,x,y,120,19,0xFFFFFF);
}
static bool kHome(){
 if(scene==Kiki::Count)return false;
 halo_rect(0,0,465,465,0);
 if(scene==Kiki::Boot){paintKiki(233,233,336);bike_garmin_ring();return true;}
 if(scene==Kiki::Charge){
  paintKiki(169,230,310);
  // Solid lightning bolt, clipped to the current render band.
  for(int y=139;y<=229;y++){
   if(y<hb.y||y>=hb.y+hb.rows)continue;
   int l,r;
   if(y<176){l=342-(y-139)*19/37;r=366-(y-139)*16/37;}
   else if(y<190){l=323-(y-176)/2;r=378-(y-176)*10/14;}
   else{l=341-(y-190)*15/39;r=368-(y-190)*41/39;}
   halo_rect(l,y,r,y,0x48F477);
  }
  char s[16];snprintf(s,sizeof s,"%d%%",kBattery);
  labelRide(s,346,279,125,54);bike_garmin_ring();return true;
 }

 paintKiki(233,112,144);roundClockDraw(23);
 if(kPopup())kNotice(233,355);
 else if(halo_clock_valid()){
  time_t stamp=time(nullptr);struct tm t;localtime_r(&stamp,&t);
  char date[24];strftime(date,sizeof date,"%Y-%m-%d",&t);labelRide(date,233,355,250,26);
 }
 // Clear the footer last so switching from the coloured ring leaves no pixels.
 halo_rect(0,376,465,465,0);
 batteryBadge(233,396);
 return true;
}
