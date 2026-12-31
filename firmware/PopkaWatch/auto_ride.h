#pragma once
// Consume each navigation start once. A lost BLE link is not a stop event.
struct AutoRideGate {
  uint32_t handled=0;
  bool legacyActive=false;
  bool consume(bool fresh,bool simulation,bool routed,bool eligible,uint32_t id){
    if(!fresh || simulation)return false;
    if(!routed){legacyActive=false;return false;}
    if(!eligible)return false;
    if(id ? handled==id : legacyActive)return false;
    legacyActive=true;
    if(id)handled=id;
    return true;
  }
};
