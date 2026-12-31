#pragma once
// BLE callback publishes only the book selector. All file access is on the UI update task.
static BhGeom sdGeom;
static bool sdVisible;
static uint32_t sdGeneration;
static BhGeom* selectedGeom(){return sdVisible?&sdGeom:bh_live;}
static bool selectedMap(){return sdVisible || bikehud_has_map();}
static uint32_t selectedVersion(){return sdVisible?(0x80000000u|sdGeneration):bh.version;}

static bool sdReadSection(File &file,uint32_t id,uint16_t section,uint8_t *raw){
  uint8_t header[16];
  if(!file || file.read(header,16)!=16 || bh_rd32(header)!=0x314d4842u || bh_rd32(header+4)!=id)return false;
  uint32_t n=bh_rd32(header+8);
  if(!n || n>1501 || section>=n || file.read(raw,20*n)!=20*n ||
     esp_rom_crc32_le(0,raw,20*n)!=bh_rd32(header+12))return false;
  const uint8_t *row=raw+20*section;
  double lat=(int32_t)bh_rd32(row)/1e7,lng=(int32_t)bh_rd32(row+4)/1e7;
  uint32_t offset=bh_rd32(row+8),len=bh_rd32(row+12),crc=bh_rd32(row+16);
  if(fabs(lat)>85 || fabs(lng)>180 || offset<16+20*n || !len || len>BH_MAX_RAW ||
     (uint64_t)offset+len>file.size() || !file.seek(offset) || file.read(raw,len)!=len ||
     esp_rom_crc32_le(0,raw,len)!=crc)return false;
  sdGeom.ok=false;sdGeom.lat=lat;sdGeom.lng=lng;
  return bh_parse_geom(&sdGeom,raw,len);
}
static bool sdLoadSection(uint32_t id,uint16_t section){
  char path[52];
  if(!id)strcpy(path,"/CITY.bhm");
  else snprintf(path,sizeof path,"/%08lX.bhm",(unsigned long)id);
  if(!SD_MMC.exists(path))snprintf(path,sizeof path,"/bike/routes/%08lX.bhm",(unsigned long)id);
  if(!SD_MMC.exists(path))return false;
  File file=SD_MMC.open(path,FILE_READ);
  if(!file)return false;
  const uint32_t caps=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
  BhGeom *g=&sdGeom;
  if(!g->pts){
      g->pts = (BhPt *)heap_caps_calloc(BH_MAX_PTS, sizeof(BhPt), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->roads = (BhRoad *)heap_caps_calloc(BH_MAX_ROADS, sizeof(BhRoad), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->labels = (BhLabel *)heap_caps_calloc(BH_MAX_LABELS, sizeof(BhLabel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->pois = (BhPoi *)heap_caps_calloc(BH_MAX_POIS, sizeof(BhPoi), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      g->terrain = (int16_t *)heap_caps_calloc(BH_TERRAIN_SIDE * BH_TERRAIN_SIDE, sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    if(!g->pts || !g->roads || !g->labels || !g->pois || !g->terrain){
      free(g->pts);free(g->roads);free(g->labels);free(g->pois);free(g->terrain);sdGeom={};return false;
    }
  }
  uint8_t *raw=(uint8_t*)heap_caps_malloc(BH_MAX_RAW,caps);
  if(!raw)return false;
  bool ok=sdReadSection(file,id,section,raw);
  free(raw);
  return ok;
}

// CITY.bhm uses id zero. Cache only its index (20 bytes per cell), never the whole city.
static uint8_t *cityRows;
static int cityCount;
static bool cityChecked;
static void cityOpen(){
 if(cityChecked)return;
 cityChecked=true;
 if(!SD_MMC.exists("/CITY.bhm"))return;
 File file=SD_MMC.open("/CITY.bhm",FILE_READ);
 uint8_t h[16];
 if(!file || file.read(h,16)!=16 || bh_rd32(h)!=0x314d4842u || bh_rd32(h+4)!=0)return;
 uint32_t n=bh_rd32(h+8);
 if(!n || n>1501)return;
 uint8_t *rows=(uint8_t*)heap_caps_malloc(n*20,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!rows)return;
 if(file.read(rows,n*20)!=n*20 || esp_rom_crc32_le(0,rows,n*20)!=bh_rd32(h+12)){
  free(rows);return;
 }
 cityRows=rows;cityCount=n;
}
static int cityNearest(double lat,double lng,int previous){
 double k=111320.0*cos(lat*0.01745329252);
 double best=1250.0*1250.0;
 int match=-1;
 for(int i=0;i<cityCount;i++){
  const uint8_t *row=cityRows+20*i;
  if(!bh_rd32(row+12))continue;
  double x=((int32_t)bh_rd32(row+4)/1e7-lng)*k;
  double y=((int32_t)bh_rd32(row)/1e7-lat)*110540;
  double d=x*x+y*y;
  if(i==previous && d<1250.0*1250.0)d*=0.90;
  if(d<best){best=d;match=i;}
 }
 return match;
}
static void sdMapTick(bool mounted){
 static uint32_t loaded,seen,cityAck,failedId,retry;
 static int index=-1,failedIndex=-1;
 uint32_t id,stamp;uint16_t slot;
 portENTER_CRITICAL(&bh_publish_mux);
 id=sdRequest;slot=sdSection;stamp=sdRequestMs;
 portEXIT_CRITICAL(&bh_publish_mux);
 bool active=false;
 if(mounted && bikehud_nav_fresh()){
  cityOpen();
  auto use=[&](uint32_t key,int cell){
   if(cell<0)return false;
   if(index==cell && loaded==key)return true;
   if(failedId==key && failedIndex==cell && millis()-retry<15000)return false;
   index=-1;
   if(!sdLoadSection(key,cell)){
    failedId=key;failedIndex=cell;retry=millis();return false;
   }
   loaded=key;index=cell;sdGeneration++;
   return true;
  };
  if(id && (bh.flags&BH_FLAG_ROUTE) && millis()-stamp<3200 && use(id,slot)){
   double x=(bh.lng-sdGeom.lng)*111320*cos(bh.lat*0.01745329252);
   double y=(bh.lat-sdGeom.lat)*110540;
   active=x*x+y*y<1000000;
   if(!active){failedId=id;failedIndex=slot;retry=millis();}
   if(active && stamp!=seen){
    uint8_t reply[7]={0x94};memcpy(reply+1,&id,4);memcpy(reply+5,&slot,2);
    bh_notify(reply,7);seen=stamp;
   }
  }
  if(!active && cityCount && (!(bh.flags&BH_FLAG_ROUTE) || aheadCount>=2)){
   int cell=cityNearest(bh.lat,bh.lng,loaded?-1:index);
   active=use(0,cell);
   if(active && millis()-cityAck>=1000){
    uint8_t ack=0x95;bh_notify(&ack,1);cityAck=millis();
   }
  }
 }
 if(active!=sdVisible)sdGeneration++;
 sdVisible=active;
}
