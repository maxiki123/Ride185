#pragma once
struct RideInfo {
  uint32_t stamp, seconds;
  float km,peak,up,highest;
  int count;
};
static RideInfo review,rows[3];
static int reviewMode,firstRow,rowCount,totalRows;
static bool fromList,historyError;
static uint32_t playStart;
static const char *rideFile="/bike/rides/replay-v1.dat";
static constexpr size_t recordBytes=sizeof(RideInfo)+sizeof(ride_path);
static void finishReview(){
  review={rideStamp,bike_moving_ms/1000,(float)(bike_dist_m/1000),bike_max_speed,bike_ascent,rideHigh,ride_count};
  int usable=0;
  for(int i=0;i<ride_count;i++)if(isfinite(ride_path[i].alt))usable++;
  if(usable<2)review.highest=NAN;
  fromList=false; reviewMode=0;
  if(!bike_saved || ride_count<2) return;
  File file=SD_MMC.open(rideFile,FILE_APPEND);
  if(!file || file.size()%recordBytes ||
     file.write((const uint8_t*)&review,sizeof(review))!=sizeof(review) ||
     file.write((const uint8_t*)ride_path,sizeof(ride_path))!=sizeof(ride_path) || file.getWriteError()){
    LOG("ride: replay index write failed\n");
    historyError=true;
  }
  file.close();
}
static void listReview(int start){
  reviewMode=1; rowCount=totalRows=0; firstRow=start;
  if(!bike_sd_ok || !SD_MMC.exists(rideFile)) return;
  File file=SD_MMC.open(rideFile,FILE_READ);
  if(!file)return;
  totalRows=file.size()/recordBytes;
  for(int i=start;i<totalRows && rowCount<3;i++){
    if(!file.seek((totalRows-1-i)*recordBytes) || file.read((uint8_t*)&rows[rowCount],sizeof(review))!=sizeof(review))break;
    rowCount++;
  }
}
static void reviewInput(int dir,bool tap,int y){
  if(reviewMode==1){
    if(tap && y>=376 && totalRows>3)listReview(firstRow+3<totalRows?firstRow+3:0);
    else if(dir==2){if(firstRow>0)listReview(firstRow-3);}
    else if(dir==1 || (tap && y>=376)){
      reviewMode=0;
    }else if(tap && y>=115 && y<355){
      int i=(y-115)/80;
      if(i>=rowCount || rows[i].count<2 || rows[i].count>512)return;
      File file=SD_MMC.open(rideFile,FILE_READ);
      if(!file || !file.seek((totalRows-1-firstRow-i)*recordBytes+sizeof(review)) ||
        file.read((uint8_t*)ride_path,sizeof(ride_path))!=sizeof(ride_path))return;
      review=rows[i];fromList=true;reviewMode=2;playStart=millis();
    }
  }else if(dir==1 || dir==2 || (tap && y>395)){
    if(fromList)listReview(firstRow);else reviewMode=0;
  }else if(dir==-1 || tap){
    int pages=isfinite(review.highest)?3:2;
    reviewMode=2+(reviewMode-2+1)%pages;
    playStart=millis();
  }
}
static bool reconnectHidden;
