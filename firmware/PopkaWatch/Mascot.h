#pragma once
#include "Kiki.h"
static Kiki::Theme mascot;
static uint16_t *portrait;
static Kiki::Scene scene=Kiki::Count;
static void setMascot(bool on){
 mascot.toggle(on);
 if(bh_prefs_open)bh_prefs.putBool("kiki",on);
}
static void paintKiki(int cx,int cy,int side){
 if(scene==Kiki::Count || mascot.loaded!=int(scene))return;
 const int n=Kiki::assets[scene].size,l=cx-side/2,t=cy-side/2;
 int x0=max(l,int(hb.bx)),x1=min(l+side,int(hb.bx+hb.w));
 for(int y=max(t,int(hb.y));y<min(t+side,int(hb.y+hb.rows));++y){
  auto src=portrait+((y-t)*n/side)*n;
  auto dst=halo_row(y);
  for(int x=x0;x<x1;++x){uint16_t p=src[(x-l)*n/side];if(p)dst[x]=p;}
 }
}
