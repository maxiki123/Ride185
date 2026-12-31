package com.bikehud.nav

import java.io.File
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder

// Only the current service's file is available for BLE recovery. Each record is 32 bytes.
internal class RideJournal(private val root: File) {
    private var file: File? = null
    private var owner = 0
    private var last: Int? = null
    private var floor = 0
    private fun buffer(n: Int) = ByteBuffer.allocate(n).order(ByteOrder.LITTLE_ENDIAN)

    @Synchronized fun start() {
        if (file != null) return
        archived=null;owner=0
        root.mkdirs()
        file = File.createTempFile("ride-"+System.currentTimeMillis()+"-", ".trk",root)
        last = null
    }

    private var archived:File?=null
    @Synchronized fun finish():File? {
        archived=file
        file=null;last=null
        return archived
    }
    @Synchronized fun stop() {
        file=null; owner=0; last=null
    }

    @Synchronized fun append(tick:Int, lat:Int, lng:Int, speed:Float, height:Float, accuracy:Float, heading:Float, utc:Int) {
        val target=file ?: return
        if(last?.let { tick-it <= 0 } == true) return
        val bytes=buffer(32).putInt(tick).putInt(lat).putInt(lng).putFloat(speed)
            .putFloat(height).putFloat(accuracy).putFloat(heading).putInt(utc).array()
        RandomAccessFile(target,"rw").use { out ->
            val pos=out.length()/32*32
            out.seek(pos);out.write(bytes)
        }
        last=tick
    }

    @Synchronized fun answer(request:ByteArray, mtu:Int):ByteArray? {
        if (request.size!=9 || mtu<46) return null
        val b=ByteBuffer.wrap(request).order(ByteOrder.LITTLE_ENDIAN)
        val op=b.get().toInt() and 255
        val token=b.int
        val cursor=b.int
        if(token==0)return null
        if(op==0x92){if(owner==token)stop();return null}
        if(op==0x90 && owner!=token){
            start()
            owner=token
            floor=cursor
        }
        val result=buffer(11+32*minOf(7,(mtu-14)/32))
        result.put(0x0b.toByte()).putInt(token).putInt(cursor).put(0.toByte()).put(0.toByte())
        val target=file ?: archived
        if(owner!=token || cursor-floor<0 || target==null){
            result.put(10,2.toByte())
            return result.array().copyOf(11)
        }
        if(op==0x90){
            result.put(10,3.toByte())
            return result.array().copyOf(11)
        }
        RandomAccessFile(target,"r").use { input ->
            var l=0L
            val count=input.length()/32
            var r=count
            while(l<r){
                val mid=(l+r)/2
                input.seek(mid*32)
                if(Integer.reverseBytes(input.readInt())-cursor<=0) l=mid+1 else r=mid
            }
            input.seek(l*32)
            val n=minOf((count-l).toInt(),result.remaining()/32)
            input.readFully(result.array(),11,n*32)
            result.put(9,n.toByte()).put(10,if(l+n<count) 1.toByte() else 0.toByte())
            return result.array().copyOf(11+n*32)
        }
    }
}
