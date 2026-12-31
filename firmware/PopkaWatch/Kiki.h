#pragma once
#include <stdint.h>
#include <stddef.h>
namespace Kiki {
enum Scene { Wait, Gps, Lost, Low, OffRoute, Medal, Boot, Clock, Ride, Charge, Pause, Finish, Count };
struct Asset { const char* path; int size,x,y; uint32_t crc; };
static const Asset assets[]={
#include "KikiAssets.h"
};
static_assert(sizeof(assets)/sizeof(Asset)==Count,"Kiki asset count");
struct Theme {
 bool enabled=true;
 int loaded=-1;
 void toggle(bool value){enabled=value;loaded=-1;}
 // Call on the UI thread before a frame; invalidate on card removal.
 template<class FS> bool prepare(FS& sd,bool mounted,Scene id,uint16_t* buf,size_t capacityBytes){
   loaded=-1;
   if(!enabled||!mounted||!buf||unsigned(id)>=Count)return false;
   const auto &a=assets[id];
   size_t len=a.size*a.size*2u;
   if(capacityBytes<len)return false;
   auto f=sd.open(a.path,"r");
   if(!f||f.size()!=len)return false;
   auto p=reinterpret_cast<uint8_t*>(buf);
   if(f.read(p,len)!=len)return false;
   uint32_t crc=~0u;
   for(size_t i=0;i<len;i++){
     crc^=p[i];
     for(int bit=0;bit<8;bit++)crc=(crc>>1)^((0u-(crc&1u))&0xedb88320u);
   }
   if(~crc!=a.crc)return false;
   loaded=id;return true;
 }
 // Pass halo_row(y), hb.bx, hb.w. Black leaves the underlying UI intact.
 bool row(Scene id,const uint16_t* buf,int y,uint16_t* dst,int bx,int width)const{
   if(!enabled||unsigned(id)>=Count||loaded!=int(id)||!buf||!dst)return false;
   const auto &a=assets[id];
   if(y>=a.y&&y<a.y+a.size){
     auto src=buf+(y-a.y)*a.size;
     for(int x=a.x;x<a.x+a.size;x++)
       if(x>=bx&&x<bx+width&&src[x-a.x])dst[x]=src[x-a.x];
   }
   return true;
 }
};
}
