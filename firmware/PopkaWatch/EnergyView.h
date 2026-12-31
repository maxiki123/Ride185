static void batteryBadge(int x,int y,bool compact=false){
 const auto &e=endurance;
 if(e.pct<0)return;
 uint32_t color=e.pct>=50?0x51E5A3:e.pct>=20?0xFFD250:0xFF5967;
 int l=x-(compact?16:46);
 // Draw a complete scanline within each core's clip, including the bottom edge.
 const int filled=(23*e.pct+99)/100;
 const int left=max(l,int(hb.x0)),right=min(l+33,int(hb.x1));
 if(left<=right){
  const uint16_t fg=halo_565(color),inside=halo_565(0x0A1321);
  for(int row=max(y-10,int(hb.y));row<=min(y+10,int(hb.y+hb.rows-1));++row){
   auto dst=halo_row(row);
   int dy=row-y,d=abs(dy);
   int inset=d==10?3:d==9?1:0;
   for(int col=left;col<=right;col++){
    int u=col-l;
    if(u>30){if(d<=3)dst[col]=fg;continue;}
    if(u<inset||u>30-inset)continue;
    bool border=d>=8||u<3||u>27;
    bool bar=d<=5&&u>=4&&u<4+filled;
    bool bolt=e.charging&&d<=6&&(dy<0?(u>=10-dy&&u<=14-dy):
              dy==0?(u>=10&&u<=20):(u>=16-dy&&u<=20-dy));
    dst[col]=bolt?halo_565(0xFFFFFF):(border||bar)?fg:inside;
   }
  }
 }
 if(!compact){
  char val[10];snprintf(val,sizeof val,"%d%%",e.pct);
  labelRide(val,x+21,y,62,24,color);
 }
}
static void energyTime(char *s,uint64_t ms){
 unsigned sec=ms/1000;
 snprintf(s,32,"%02u:%02u:%02u",sec/3600,sec/60%60,sec%60);
}
static void energyRow(int y,const char *key,const char *val){
 labelRide(key,154,y,140,24,0xBED3EB);
 labelRide(val,308,y,155,25);
}
static void energyDraw(){
 const auto &e=endurance;char v[32];
 if(sub==1){
  const auto &b=gaugeView;
  labelRide("电池诊断",233,61,222,30,ice);
  if(!b.ok||!b.present)labelRide("暂无数据",233,218,240,26);
  else{
   snprintf(v,sizeof v,"%u mV",unsigned(b.mv));energyRow(117,"电压",v);
   if(b.currentValid){snprintf(v,sizeof v,"%+d mA",int(b.currentMa));energyRow(161,"电流",v);}
   else energyRow(161,"电流","--");
   if(b.currentValid){
    snprintf(v,sizeof v,"%d mW",int(b.mv)*int(b.currentMa)/1000);
    energyRow(205,"电池功率",v);
   }else energyRow(205,"电池功率","--");
   energyTime(v,e.covered);energyRow(249,"有效采样",v);
   if(e.covered){
    snprintf(v,sizeof v,"%.1f mWh",e.twiceUwMs/7200000000.0);
    energyRow(293,e.active?"累计能耗":"上次能耗",v);
   }else energyRow(293,"累计能耗","--");
   labelRide("负值放电  正值充电",233,344,295,21,ice);
  }
  labelRide("返回",233,400,150,22);return;
 }
 labelRide("电池与续航",233,82,235,30,ice);
 if(!e.active&&!e.elapsed)labelRide("左滑查看电池诊断",233,225,340,26);
 else{
  energyTime(v,e.elapsed);energyRow(150,e.active?"运行时间":"上次运行",v);
  energyTime(v,e.screen);energyRow(192,"亮屏时间",v);
  snprintf(v,sizeof v,"%.1f mAh",e.used());energyRow(234,"累计耗电",v);
  if(e.covered){
   snprintf(v,sizeof v,"%.1f mA",e.twiceMaMs/(2.0*e.covered));energyRow(276,"平均电流",v);
  }
  if(e.elapsed>e.covered+6000){
   snprintf(v,sizeof v,"缺测 %lu 秒",(unsigned long)((e.elapsed-e.covered)/1000));
   labelRide(v,233,318,295,21,amberRide);
  }else labelRide("左滑查看电池诊断",233,318,295,21,ice);
 }
 labelRide(!bike_sd_ok?"存储卡未连接":powerLogState<0?"记录写入失败":powerLogState>0?"已写入存储卡":"等待记录",233,359,244,21,ice);
 labelRide("返回",233,400,150,22);
}
