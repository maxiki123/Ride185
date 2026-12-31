package com.bikehud.nav

import java.io.*
import kotlin.math.*

internal class Simulation(val route:RideRoute, val lake:Boolean=false){
    private var last=-1L
    var seconds=0.0
        private set
    var along=0.0
        private set
    var speed=0.0
        private set
    val duration=if(lake)3600.0 else route.distanceM*3.6/22
    val done get()=seconds>=duration
    val maxSpeed=if(lake)route.cum.zipWithNext{a,b->(b-a)*.9}.maxOrNull()?:0.0 else 22.0
    fun advance(now:Long,rate:Double,paused:Boolean){
        if(last>=0 && !paused)seconds=min(duration,seconds+(now-last).coerceAtLeast(0)*rate/1000)
        last=now
        val t=seconds/duration*route.cum.lastIndex
        val i=t.toInt().coerceIn(0,route.cum.lastIndex-1)
        val span=route.cum[i+1]-route.cum[i]
        along=when{done->route.distanceM;lake->route.cum[i]+span*(t-i);else->seconds*22/3.6}
        speed=when{done||paused->0.0;lake->span*route.cum.lastIndex*3.6/duration;else->22.0}
    }
    fun save(dir:File):File{
        check(done)
        dir.mkdirs()
        val temp=File.createTempFile("sim",".tmp",dir)
        val out=File(dir,"${System.currentTimeMillis()}.sim")
        try{
            DataOutputStream(temp.outputStream().buffered()).use{w->
                w.writeDouble(route.distanceM);w.writeDouble(duration);w.writeDouble(maxSpeed)
                w.writeInt(route.points.size)
                for(p in route.points){w.writeDouble(p.lng);w.writeDouble(p.lat)}
                w.writeBoolean(lake)
            }
            check(temp.renameTo(out))
            return out
        }finally{temp.delete()}
    }
}
