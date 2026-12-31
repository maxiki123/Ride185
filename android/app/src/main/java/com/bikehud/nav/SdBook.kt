package com.bikehud.nav

import java.io.*
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32
import kotlin.math.ceil

internal object SdBook {
    fun id(ride:RideRoute):Int {
        val crc=CRC32()
        val pair=ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
        for(p in ride.points){
            pair.putInt(0,Geo.e7(p.lat));pair.putInt(4,Geo.e7(p.lng));crc.update(pair.array())
        }
        return crc.value.toInt().let{if(it==0)1 else it}
    }
    fun name(ride:RideRoute)="%08X.bhm".format(java.util.Locale.ROOT,id(ride))
    fun index(along:Double)=((along+500)/1000).toInt()
    private fun sections(r:RideRoute)=ceil(r.distanceM/1000).toInt()+1
    private fun distance(r:RideRoute,i:Int)=minOf(i*1000.0,r.distanceM)
    fun requiredKeys(r:RideRoute,options:MapVec.Options):List<Long>{
        val keys=linkedSetOf<Long>()
        repeat(sections(r)){i->
            keys.addAll(MapVec.requiredKeys(r.pose(distance(r,i)).first,options.halfM))
        }
        return keys.toList()
    }
    // BHM1 header, then fixed-width index. Payloads use the existing uncompressed v3 vector codec.
    fun write(file:File,ride:RideRoute,options:MapVec.Options,progress:(Int,Int)->Unit){
        writeSections(file,id(ride),sections(ride),progress){i->
            val at=distance(ride,i)
            val center=ride.pose(at).first
            center to MapVec.build(center,center,ride,null,at,options)
        }
    }
    fun writeCity(file:File,region:Region,options:MapVec.Options,progress:(Int,Int)->Unit){
        writeSections(file,0,region.cells.size,progress){i->
            val center=region.cells[i]
            center to MapVec.build(center,center,null,null,0.0,options)
        }
    }
    private fun writeSections(file:File,identifier:Int,n:Int,progress:(Int,Int)->Unit,build:(Int)->Pair<LatLng,MapVec.Packet>){
        require(n in 1..1501)
        val table=ByteBuffer.allocate(16+20*n).order(ByteOrder.LITTLE_ENDIAN)
        table.putInt(0x314d4842).putInt(identifier).putInt(n).putInt(0)
        RandomAccessFile(file,"rw").use{out->
            out.setLength(0);out.seek(table.capacity().toLong())
            repeat(n){i->
                val (center,packet)=build(i)
                require(packet.tilesReady==packet.tilesTotal){"第 ${i+1} 段还缺 ${packet.tilesTotal-packet.tilesReady} 块底图，请返回路书补下载"}
                require(packet.raw.size<=204800 && (identifier==0 || packet.raw.isNotEmpty())){"第 ${i+1} 段地图数据异常"}
                table.putInt(Geo.e7(center.lat)).putInt(Geo.e7(center.lng))
                    .putInt(out.filePointer.toInt()).putInt(packet.raw.size)
                    .putInt(CRC32().apply{update(packet.raw)}.value.toInt())
                out.write(packet.raw)
                progress(i+1,n)
            }
            require(out.filePointer>table.capacity()){"所选范围没有可绘制的道路数据"}
            val data=table.array()
            table.putInt(12,CRC32().apply{update(data,16,n*20)}.value.toInt())
            out.seek(0);out.write(data)
        }
    }
}
