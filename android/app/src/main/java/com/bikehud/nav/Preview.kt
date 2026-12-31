package com.bikehud.nav

// Retain original road vertices. Thin only dense sections to fit the negotiated MTU.
fun previewOffsets(cum:List<Double>,start:Double,end:Double,capacity:Int):List<Double>{
    val limit=minOf(end,start+285.0)
    val at=cum.binarySearch(start).let{if(it<0)-it-1 else it+1}
    val offsets=mutableListOf(start)
    for(i in at until cum.size){
        val d=cum[i]
        if(d>=limit)break
        if(d-offsets.last()>=1.0)offsets.add(d)
    }
    offsets.add(limit)
    if(offsets.size<=capacity)return offsets
    return List(capacity){offsets[it*(offsets.size-1)/(capacity-1)]}
}
