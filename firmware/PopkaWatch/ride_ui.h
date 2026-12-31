#pragma once
static constexpr uint32_t lime=0x38FA22,skyBlue=0x0089FF,amberRide=0xFFB500;
static void labelRide(const char *s,int x,int y,int width,int size,uint32_t color=0xFFFFFF){
  if(!bike_ink_text(s,x,y,width,size,color))bh_caption(s,x,y-size*.55f,width,size/17.f,color,0);
}
static void rideButton(int y,const char *s,uint32_t color,int w=286){
  halo_rrect(233-w/2,y-30,233+w/2,y+30,29,color,1);
  labelRide(s,233,y,w-16,35,(color==lime||color==0xFFC343)?0:0xFFFFFF);
}
static void rideLine(int x,int y,int u,int v,uint32_t c,int r=4){
  if(hb.y>max(y,v)+r || hb.y+hb.rows<min(y,v)-r)return;
  bike_map_line(x,y,u,v,c,r);
}
static constexpr uint32_t surface=0x080F1F,mint=0x8BEDCB,lilac=0xCDBDFF,ice=0xA5CBFF;
#include "EnergyView.h"
static void backChevron(){
  rideLine(216,393,233,409,0xFFFFFF);rideLine(233,409,250,393,0xFFFFFF);
}
static void btIcon(int y,uint32_t c){
  rideLine(233,y-45,233,y+45,c);rideLine(233,y-45,265,y-19,c);
  rideLine(265,y-19,201,y+23,c);rideLine(201,y-23,265,y+19,c);rideLine(265,y+19,233,y+45,c);
}
static void rideBase(){
  halo_rect(0,0,465,465,0x080F1F);
}
static void bike_draw_panel(){
  char dur[24],dist[32],buf[40];
  unsigned sec=bike_moving_ms/1000;
  snprintf(dur,sizeof dur,"%02u:%02u:%02u",sec/3600,sec/60%60,sec%60);
  snprintf(dist,sizeof dist,"%.2f km",bike_dist_m/1000.);
  rideBase();
  if(bike_panel==BIKE_RESULT){
    labelRide("骑行结束",233,47,232,33);
    labelRide(!bike_saved?"未保存到卡":historyError?"仅保存日志":"已保存",233,83,230,24,bike_saved?lime:amberRide);

    int n=review.count;
    if(n>=2){
      if(scene==Kiki::Finish)paintKiki(130,163,120);else{
      float top=ride_path[0].lat,bottom=top,left=ride_path[0].lon,right=left;
      for(int i=1;i<n;i++){
        auto &q=ride_path[i];top=fmaxf(top,q.lat);bottom=fminf(bottom,q.lat);left=fminf(left,q.lon);right=fmaxf(right,q.lon);
      }
      float k=cosf(top*.017453293f),scale=fminf(105/fmaxf(1e-6f,(right-left)*k),76/fmaxf(1e-6f,top-bottom));
      auto X=[&](int i){return 133+(ride_path[i].lon-left-(right-left)/2)*k*scale;};
      auto Y=[&](int i){return 161+(top-ride_path[i].lat-(top-bottom)/2)*scale;};

      for(int i=1;i<n;i++)if(!ride_path[i].gap)rideLine(X(i-1),Y(i-1),X(i),Y(i),0xA5CBFF,2);
      halo_circle(X(0),Y(0),5,0x8BEDCB,1);halo_circle(X(n-1),Y(n-1),5,0xFF9083,1);
      }
      labelRide(dist,288,140,186,31);
      labelRide(dur,288,182,186,26,0xA5CBFF);
      if(bike_moving_ms){
        snprintf(buf,sizeof buf,"均速 %.1f  极速 %.1f",bike_dist_m*3600./bike_moving_ms,bike_max_speed);
        labelRide(buf,233,251,346,26);
      }
      if(isfinite(review.highest)){
        snprintf(buf,sizeof buf,"累计爬升 %.0f m",bike_ascent);labelRide(buf,233,296,300,24,0x8BEDCB);
      }
    }else if(scene==Kiki::Finish){paintKiki(233,175,138);labelRide("无有效轨迹",233,276,280,29);}else labelRide("无有效轨迹",233,199,280,29);
    rideButton(359,review.count>=2?"查看轨迹":"无有效轨迹",review.count>=2?skyBlue:0x474747,224);
    labelRide("完成",233,411,138,26);return;
  }
}
static void drawReview(bool live=false){
 int reviewMode=live?sub+1: ::reviewMode;
 RideInfo review=::review;
 if(live)review={rideStamp,bike_moving_ms/1000,(float)(bike_dist_m/1000),bike_max_speed,bike_ascent,rideHigh,ride_count};
  rideBase();char s[60];
  if(reviewMode==1){
    labelRide("骑行记录",233,78,258,45);
    if(!rowCount)labelRide(bike_sd_ok?"暂无骑行记录":"未检测到存储卡",233,230,362,36);
    for(int i=0;i<rowCount;i++){
      int y=153+80*i;
      time_t stamp=rows[i].stamp;struct tm t;localtime_r(&stamp,&t);
      if(stamp>=1735689600)snprintf(s,sizeof s,"%02d月%02d日",t.tm_mon+1,t.tm_mday);
      else strcpy(s,"日期未知");
      labelRide(s,145,y,158,32);
      snprintf(s,sizeof s,"%.2f km",rows[i].km);labelRide(s,321,y,158,36);
      halo_rect(70,y+39,396,y+40,0xBABABA);
    }
    if(totalRows>3)labelRide(firstRow+3<totalRows?"下一页":"第一页",233,400,180,27);else backChevron();return;
  }
  const int n=review.count;
  if(n<2 || n>512)return;
  if(reviewMode==2){
    halo_rect(0,0,465,465,0x080F1F);
    labelRide("轨迹回放",233,57,228,42);
    snprintf(s,sizeof s,"%.2f km",review.km);labelRide(s,233,100,261,42);
    halo_rect(0,131,465,465,0x171A1E);
    float a=ride_path[0].lat,b=a,c=ride_path[0].lon,d=c;
    for(int i=1;i<n;i++){
      auto &p=ride_path[i];a=fminf(a,p.lat);b=fmaxf(b,p.lat);c=fminf(c,p.lon);d=fmaxf(d,p.lon);
    }
    float k=cosf((a+b)*0.00872664626f);
    float z=fminf(300/fmaxf((d-c)*k,.00005f),212/fmaxf(b-a,.00005f));
    auto X=[&](int i){return 233+((ride_path[i].lon-c)-(d-c)*.5f)*k*z;};
    auto Y=[&](int i){return 270-((ride_path[i].lat-a)-(b-a)*.5f)*z;};
    const BhGeom *g=bh_live;
    if(g && g->ok){
      float ox=233+((g->lng-c)-(d-c)*.5)*k*z,oy=270-((g->lat-a)-(b-a)*.5)*z;
      for(int j=0;j<g->nroad;j++){
        auto &r=g->roads[j];
        if(r.cls>7 || r.cls==3 || r.begin+r.n>g->npt)continue;
        float x=0,y=0;
        for(int i=0;i<r.n;i++){
          auto p=g->pts[r.begin+i];
          float u=ox+p.e*z/111320,v=oy-p.n*z/110540;
          if(i && u>=0 && u<466 && v>=136 && v<466 && x>=0 && x<466 && y>=136 && y<466)
            rideLine(x,y,u,v,0x373B41,3);
          x=u;y=v;
        }
      }
    }
    for(int pass=0;pass<2;pass++)for(int i=1;i<n;i++)if(!ride_path[i].gap)
      rideLine(X(i-1),Y(i-1),X(i),Y(i),pass?skyBlue:0xFFFFFF,pass?5:8);
    halo_circle(X(0),Y(0),15,0x21CB32,1);halo_circle(X(0),Y(0),8,0xFFFFFF,1);
    halo_circle(X(n-1),Y(n-1)-9,14,0xFF2635,1);halo_circle(X(n-1),Y(n-1)-9,7,0xFFFFFF,1);
    int i=1+((millis()-playStart)%12000)*(n-1)/12000;
    float x=X(i),y=Y(i),angle=atan2f(y-Y(i-1),x-X(i-1));
    for(int j=-1;j<=1;j+=2){
      float u=x+18*cosf(angle+j*2.4f),v=y+18*sinf(angle+j*2.4f);
      rideLine(u,v,x+13*cosf(angle),y+13*sinf(angle),0xFFFFFF,7);
      rideLine(u,v,x+13*cosf(angle),y+13*sinf(angle),0x0877E9,4);
    }
    return;
  }
  bool elev=reviewMode==4;
  labelRide(elev?"海拔分析":"速度分析",233,65,260,42);
  if(elev && !isfinite(review.highest)){labelRide("暂无海拔数据",233,227,355,36);return;}
  labelRide(elev?"累计爬升":"均速",233,117,218,30);
  if(elev)snprintf(s,sizeof s,"%.0f m",review.up);
  else snprintf(s,sizeof s,"%.1f km/h",review.seconds?review.km*3600./review.seconds:0.);
  labelRide(s,233,166,342,58);
  auto value=[&](int i){return elev?ride_path[i].alt:ride_path[i].speed;};
  float lo=1e8,hi=-1e8;
  for(int i=0;i<n;i++)if(isfinite(value(i))){lo=fminf(lo,value(i));hi=fmaxf(hi,value(i));}
  int last=-1;uint32_t col=elev?0x41F726:0x00E5FA;
  for(int x=0;x<=350;x++){
    float f=x*(n-1)/350.f;int i=(int)f,j=min(n-1,i+1);
    if(!isfinite(value(i)) || !isfinite(value(j)) || ride_path[j].gap){last=-1;continue;}
    int y=316-(int)(100*(value(i)+(value(j)-value(i))*(f-i)-lo)/fmaxf(.1f,hi-lo));
    for(int b=0;b<8;b++){
      int l=max(y,215+b*14);if(l<229+b*14)halo_rect(58+x,l,58+x,228+b*14,elev?0x189615-b*0x021002:0x008B95-b*0x000E0F);
    }
    if(last>=0)rideLine(57+x,last,58+x,y,col,3);last=y;
  }
  halo_rect(61,327,405,328,0xFFFFFF);
  if(elev)snprintf(s,sizeof s,"最高海拔 %.0f m",review.highest);
  else snprintf(s,sizeof s,"极速 %.1f km/h",review.peak);
  labelRide(s,233,371,300,36);
}

static void cardGlyph(int x,int y,int id,uint32_t c){
  if(id==0){
    halo_circle(x,y,13,c,1);
    for(int i=0;i<8;i++){
      float a=i*.785398f;
      rideLine(x+19*cosf(a),y+19*sinf(a),x+25*cosf(a),y+25*sinf(a),c,3);
    }
  }else if(id==1){
    for(int i=-1;i<=1;i++){halo_circle(x-21,y+i*15,3,c,1);rideLine(x-10,y+i*15,x+21,y+i*15,c,3);}
  }else if(id==2){
    rideLine(x,y-24,x,y+24,c,3);
    for(int j=-1;j<=1;j+=2){
      rideLine(x,y+j*24,x+15,y+j*11,c,3);
      rideLine(x+15,y+j*11,x-15,y-j*12,c,3);
    }
  }else if(id==4){
    halo_circle(x,y,21,c,1);halo_circle(x,y,16,0x080F1F,1);
    rideLine(x,y-11,x,y,c,2);rideLine(x,y,x+9,y+5,c,2);
  }else if(id==5){
    for(int j=-1;j<=1;j++)rideLine(x+j*19,y-17,x+j*19,y+17,c,3);
    for(int j=-1;j<=1;j+=2){rideLine(x+j*19,y-17,x,y-23,c,3);rideLine(x+j*19,y+17,x,y+11,c,3);}
  }else{
    for(int i=-1;i<=1;i++){
      int h=y+i*16,u=x+(i==0?10:-10);
      rideLine(x-24,h,x+24,h,c,2);
      halo_circle(u,h,6,c,1);
    }
  }
}
static void drawLivePath(){
  if(hb.y>=344 || hb.y+hb.rows<136)return;
  bool map=bh_scene_valid && selectedMap();
  bool guided=(bh.flags&BH_FLAG_ROUTE) && !bh_lost_route() && !bh_at_goal();
  float angle=gpsHeading?bh.bearing_deg*.017453293f:0;
  float cs=map?bh_camera_cos:cosf(angle),sn=map?bh_camera_sin:sinf(angle);
  float scale=map?bh_disp_scale/1.2f:0.8f;
  float cy=map?285:(guided?294:235);
  double mx=111320*cos(bh.lat*.01745329252);
  if(!map && !guided && bike_recording && ride_count>1){
    float radius=40;
    for(int i=0;i<ride_count;i++)radius=fmaxf(radius,hypotf((ride_path[i].lon-bh.lng)*mx,(ride_path[i].lat-bh.lat)*110540));
    scale=88/radius;
  }
  for(int pass=0;pass<2;pass++){
  float px=0,py=0;
  auto point=[&](float e,float n,bool gap,uint32_t color){
    float x=233+(e*cs-n*sn)*scale,y=cy-(e*sn+n*cs)*scale;
    if(!gap && fmaxf(y,py)>=130 && fminf(y,py)<=350 && fmaxf(x,px)>=0 && fminf(x,px)<466){
      rideLine(lroundf(px),lroundf(py),lroundf(x),lroundf(y),pass?color:0xFFFFFF,pass?5:7);
    }
    px=x;py=y;
  };
  if(bike_recording && !bh_set_get(BH_SET_WALKED))for(int i=0;i<ride_count;i++){
    const auto &p=ride_path[i];
    point((p.lon-bh.lng)*mx,(p.lat-bh.lat)*110540,!i||p.gap,guided?0x8B96A4:0x0878FF);
    if(pass && !i && px>20 && px<446 && py>148 && py<332)halo_circle(px,py,7,0x13BD68,1);
  }
  if(guided)for(int i=0;i<aheadCount;i++)point(aheadPath[i].e,aheadPath[i].n,i==0,opt.color?0x956AFF:0x00B86B);
  }
  float a=map && bh_set_get(BH_SET_ORIENT)?bh_camera_angle*.017453293f:0;
  if(!gpsHeading && guided && aheadCount>=2){
    float e=aheadPath[1].e-aheadPath[0].e,n=aheadPath[1].n-aheadPath[0].n;
    a=atan2f(e*cs-n*sn,e*sn+n*cs);
  }else if(!gpsHeading){
    halo_circle(233,cy,11,0xFFFFFF,1);halo_circle(233,cy,8,0x1267ED,1);return;
  }
  float c=cosf(a),q=sinf(a);
  for(int pass=0;pass<2;pass++){
    for(int i=-14;i<=14;i++){
      float y=11-.45f*(14-abs(i)),top=-21+2.28f*abs(i);
      rideLine(233+i*c-top*q,cy+i*q+top*c,233+i*c-y*q,cy+i*q+y*c,pass?0x1267ED:0xFFFFFF,pass?1:4);
    }
  }
}

static void dotsRide(int n,int active){
 for(int i=0;i<n;i++)halo_circle(233+20*i-10*(n-1),427,i==active?5:3,i==active?mint:0x62676D,1);
}
static void uiRow(int i,const char *title,const char *value,uint32_t accent=mint){
 int y=142+i*92;
 int t=opt.animation?max(0,160-int(millis()-motionStart)):0;
 y+=t*t/2000;
 if(i<2)halo_rect(75,y+45,391,y+46,0x344258);
 if(value && *value){
  labelRide(title,176,y,160,26);
  labelRide(value,315,y,112,22,accent);
 }else labelRide(title,233,y,254,29,accent);
}
static const char *toggleRide(bool b){return b?"开启":"关闭";}
static void durationText(char *s,unsigned ms){
 unsigned v=ms/1000;snprintf(s,24,"%02u:%02u:%02u",v/3600,v/60%60,v%60);
}
static void drawStats(){
 char s[48];
 if(!bike_recording){
  if(scene==Kiki::Ride){
   paintKiki(233,191,300);
   rideButton(381,"开始骑行",0x2185EE,198);
   return;
  }
  else if(scene==Kiki::Wait||scene==Kiki::Gps){
   paintKiki(233,120,150);
   labelRide(scene==Kiki::Wait?"等待手机连接":"等待手机定位",233,222,344,30);
  }else{
  labelRide(bikehud_nav_fresh()?"准备骑行":bh.connected?"等待手机定位":"等待手机连接",233,133,338,39);
  labelRide("BikeHud / PopkaWatch",233,199,330,24);}
  rideButton(294,"开始骑行",0x207BDD,306);
  labelRide("设置",233,366,144,22);return;
 }
 if(bike_paused){
  if(scene==Kiki::Pause){
   paintKiki(137,153,140);labelRide("已暂停",296,102,161,28,amberRide);
   durationText(s,millis()-bike_started_ms);labelRide(s,296,151,175,32);
   snprintf(s,sizeof s,"%.2f km",bike_dist_m/1000.);labelRide(s,296,196,175,25,ice);
  }else{
  labelRide("已暂停",233,67,212,32,amberRide);
  durationText(s,millis()-bike_started_ms);labelRide(s,233,132,356,52);
  snprintf(s,sizeof s,"%.2f km",bike_dist_m/1000);labelRide(s,233,191,316,29,ice);
  }rideButton(260,"继续骑行",lime);rideButton(342,"结束骑行",0xA62838,268);return;
 }
 if(rideMenu==STATS && sub>=2){drawReview(true);dotsRide(tabCount(),sub);return;}
 labelRide(bike_paused?"已暂停":"骑行数据",219,64,154,30,bike_paused?amberRide:mint);batteryBadge(316,64,true);
 if(rideMenu==STATS && sub==1){
  uint32_t total=millis()-bike_started_ms;
  durationText(s,total);uiRow(0,"总时间",s);
  durationText(s,bike_moving_ms);uiRow(1,"移动时间",s,ice);
  if(bh.connected && !trackPending){durationText(s,total>bike_elapsed_ms?total-bike_elapsed_ms:0);uiRow(2,"未计时",s,lilac);}
 }else{
  bool speed=bh.connected && bikehud_nav_fresh() && gpsSpeed && !bike_paused;
  if(speed)snprintf(s,sizeof s,"%.1f",bh.speed_kmh);else durationText(s,millis()-bike_started_ms);
  labelRide(s,233,145,350,speed?94:47);
  labelRide(speed?"km/h":"总时间",233,207,220,23,ice);
  halo_rect(74,234,392,235,0x36425A);halo_rect(232,250,233,312,0x36425A);
  snprintf(s,sizeof s,"%.2f km",bike_dist_m/1000);labelRide(s,146,281,160,29,mint);
  durationText(s,bike_moving_ms);labelRide(s,319,281,156,28);
  if(rideMenu==STATS && ride_count>=2){
   snprintf(s,sizeof s,"均速 %.1f  极速 %.1f",bike_moving_ms?bike_dist_m*3600/bike_moving_ms:0,bike_max_speed);labelRide(s,233,366,304,24,ice);
  }else labelRide(rideMenu==STATS?"左右滑动":"点击查看数据",233,366,260,23,ice);
 }
 if(rideMenu==STATS)dotsRide(tabCount(),sub);
}
static void drawMenu219(){
 if(rideMenu==ENERGY){energyDraw();return;}
 char v[44]={};
 if(rideMenu==QUICK){
  batteryBadge(233,61);
  const char *names[]={"亮度调节","蓝牙连接","骑行控制","系统设置"};
  const int icon[]={0,2,1,3};const uint32_t colors[]={0xFFDA88,ice,mint,lilac};
  int t=opt.animation?max(0,160-int(millis()-motionStart)):0;
  for(int i=0;i<4;i++){
   int x=155+156*(i%2),y=160+146*(i/2)+t*t/3200;

   cardGlyph(x,y-21,icon[i],colors[i]);labelRide(names[i],x,y+33,128,23);
  }
  halo_rect(232,100,233,366,0x344258);halo_rect(81,232,385,233,0x344258);return;
 }
 if(rideMenu==STATS){drawStats();return;}
 if(rideMenu==SUMMARY){bike_draw_panel();return;}
 if(rideMenu==LIGHT){
  labelRide("屏幕亮度",233,102,264,32);
  for(int i=-1;i<=1;i+=2){int x=233+i*109;halo_circle(x,226,43,0x183865,1);rideLine(x-14,226,x+14,226,ice);if(i>0)rideLine(x,212,x,240,ice);}
  snprintf(v,sizeof v,"%d/9",rideLight+1);labelRide(v,233,226,108,37);
  halo_rrect(101,311,365,327,8,0x344258,1);halo_rrect(101,311,101+29*(rideLight+1),327,8,mint,1);
 }else if(rideMenu==LINK || rideMenu==HISTORY){
  if(rideMenu==HISTORY)labelRide("骑行结束后查看",233,218,348,29);
  else{
   btIcon(117,bh.connected?ice:amberRide);
   labelRide(bh.connected?"蓝牙已连接":"等待蓝牙连接",233,214,352,33);
   labelRide(!bh.connected?"请打开 BikeHud":trackPending?"正在补传":trackFailed?"补传中断":!bike_recording?"等待骑行":trackBound?"手机已同步":"等待手机同步",233,276,330,25,mint);
   if(bike_recording && recovered){snprintf(v,sizeof v,"已补传 %u 点",(unsigned)recovered);labelRide(v,233,324,284,24,ice);}
  }
 }else if(rideMenu==ENDRIDE || rideMenu==RESETUI){
  bool end=rideMenu==ENDRIDE;
  labelRide(end?"结束骑行?":"恢复设置?",233,101,292,35);
  if(end)snprintf(v,sizeof v,"%.2f km  %02u:%02u:%02u",bike_dist_m/1000,bike_elapsed_ms/3600000,bike_elapsed_ms/60000%60,bike_elapsed_ms/1000%60);
  labelRide(!end?"保留骑行记录":!bh.connected?"断开中  仅保存本机":trackPending?"正在补传":trackFailed?"补传中断":v,233,177,343,27,amberRide);
  rideButton(265,!end?"恢复设置":trackPending && bh.connected?"正在补传":"结束并保存",end && trackPending && bh.connected?surface:0x8C3037,264);rideButton(348,end?"继续骑行":"取消",end?lime:surface,252);return;
 }else if(rideMenu==VOICE224){
  labelRide("语音播报",233,59,235,30,ice);
  if(!sub){
   uiRow(0,"语音播报",toggleRide(vc.enabled));
   snprintf(v,sizeof v,"%d / 9",vc.volume);uiRow(1,"音量",v);
   uiRow(2,"播报模式",vc.level==1?"精简":vc.level==2?"标准":"详细");
  }else if(sub==1){
   uiRow(0,"导航提示",toggleRide(vc.nav));uiRow(1,"骑行数据",toggleRide(vc.ride));uiRow(2,"蓝牙状态",toggleRide(vc.link));
  }else{
   snprintf(v,sizeof v,"%d km",vc.km);uiRow(0,"里程提醒",v);
   uiRow(1,"语音试听",voiceState==-1?"检查语音包":voiceState==-2?"音频异常":"播放");
   uiRow(2,"当前输出",voiceOutput==1?"码表":voiceOutput==2?"手机":"关闭");
  }
  dotsRide(3,sub);
 }else if(rideMenu==CONTROL){
  labelRide("骑行控制",233,61,236,31);
  if(bike_recording){
   uiRow(0,trackPending?"正在补传":!bh.connected?"等待连接":bike_paused?"继续骑行":"暂停骑行","");
   uiRow(1,"结束骑行","",0xFFB4A8);
  }else{
   if(bikehud_nav_fresh() && (bh.flags&BH_FLAG_SIM)){
     uiRow(0,"模拟骑行","演示");uiRow(1,"真实记录","关闭");
   }else{
   uiRow(0,"自由骑行",bikehud_nav_fresh()?"开始":bh.connected?"等定位":"等连接");
   uiRow(1,"导航骑行",bikehud_nav_fresh()&&(bh.flags&BH_FLAG_ROUTE)&&!bh_at_goal()?"开始":"等路线",ice);
   }
  }
  uiRow(2,"骑行设置","",lilac);
 }else{
  labelRide(rideMenu==MAPOPT?"地图设置":rideMenu==SYSTEM?"系统设置":"骑行设置",233,59,235,30,ice);
  if(rideMenu==MAPOPT){
   if(!sub){
    int mode=bh_set_get(BH_SET_THEME);
    uiRow(0,"地图主题",mode==0?"自动":mode==1?"日间":"夜间");
    uiRow(1,"地图方向",bh_set_get(BH_SET_ORIENT)?"北向上":"航向上");
    uiRow(2,"自动缩放",toggleRide(bh_set_get(BH_SET_AUTOZOOM)));
   }else if(sub==1){
    snprintf(v,sizeof v,"%d%%",bh_set_get(BH_SET_ZOOM)*100/64);uiRow(0,"手动缩放",v);
    uiRow(1,"建筑",toggleRide(opt.buildings));uiRow(2,"道路名称",toggleRide(bh_set_get(BH_SET_NAMES)));
   }else if(sub==2){
    uiRow(0,"兴趣点",toggleRide(!bh_set_get(BH_SET_CLEAN)));uiRow(1,"已走轨迹",toggleRide(!bh_set_get(BH_SET_WALKED)));uiRow(2,"路线颜色",opt.color?"紫色":"绿色",opt.color?lilac:mint);
   }else uiRow(0,"路口放大",toggleRide(opt.junction));
  }else if(rideMenu==PREF){
   if(!sub){uiRow(0,"自动暂停",toggleRide(ride_auto_pause));uiRow(1,"自动继续",toggleRide(opt.resume));uiRow(2,"骑行常亮",toggleRide(opt.always));}
   else{uiRow(0,"定时保存",toggleRide(opt.flush));uiRow(1,"自动补传",toggleRide(opt.repair));}
  }else if(!sub){
   uiRow(0,"左滑页面",opt.reverse?"数据":"导航");uiRow(1,"滑动灵敏度",opt.sensitivity==0?"低":opt.sensitivity==1?"中":"高");uiRow(2,"界面动画",toggleRide(opt.animation));
  }else if(sub==3){uiRow(0,"小迹主题",toggleRide(mascot.enabled),mint);uiRow(1,"电池与续航","进入",ice);
  }else if(sub==2){uiRow(0,"语音播报","设置",mint);uiRow(1,"地图设置","进入");uiRow(2,"历史记录","进入");
  }else{
   snprintf(v,sizeof v,"%d s",15*opt.timeout);uiRow(0,"自动熄屏",opt.timeout?v:"关闭");uiRow(1,"存储卡",bike_sd_ok?"正常":"未连接",ice);uiRow(2,"恢复设置","",0xFFB4A8);
  }
  dotsRide(tabCount(),sub);
 }
 labelRide("返回",233,400,154,22,0xC1C6CF);
}
