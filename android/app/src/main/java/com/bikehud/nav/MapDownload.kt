package com.bikehud.nav

import android.app.*
import android.content.*
import android.os.SystemClock
import java.io.File
import kotlinx.coroutines.*

class MapDownload:Service(){
    data class Task(val id:String,val keys:List<Long>,val dir:File?,val mode:Int){
        @Volatile var label="正在准备离线地图"
        @Volatile var percent=0
        @Volatile var paused=false
        @Volatile var job:Job?=null
        fun pause(){paused=true;job?.cancel()}
    }
    companion object {
        @Volatile var current:Task?=null
            private set
        @Synchronized fun begin(ctx:Context,t:Task):Task{
            current?.let{check(it.id==t.id){"已有下载任务，请先暂停或等待完成"};return it}
            current=t
            try{ctx.startForegroundService(Intent(ctx,MapDownload::class.java))}
            catch(e:Exception){current=null;throw e}
            return t
        }
        suspend fun observe(t:Task,update:(String)->Unit){
            while(current===t){update(t.label);delay(350)}
            if(t.paused)throw CancellationException("paused")
        }
    }
    private val scope=CoroutineScope(SupervisorJob()+Dispatchers.IO)
    private var work:Job?=null
    private fun note(t:Task):Notification{
        val open=PendingIntent.getActivity(this,0,Intent(this,MainActivity::class.java),PendingIntent.FLAG_IMMUTABLE)
        return Notification.Builder(this,"offline224").setSmallIcon(android.R.drawable.stat_sys_download)
            .setContentTitle("离线地图").setContentText(t.label).setOnlyAlertOnce(true)
            .setContentIntent(open).setProgress(100,t.percent,false).build()
    }
    override fun onBind(intent:Intent?)=null
    override fun onStartCommand(intent:Intent?,flags:Int,startId:Int):Int{
        val t=current?:run{stopSelf();return START_NOT_STICKY}
        val nm=getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel("offline224","离线地图",NotificationManager.IMPORTANCE_LOW))
        startForeground(224,note(t))
        if(work?.isActive!=true)work=scope.launch{
            try{
                t.job=coroutineContext[Job]
                OsmStore.init(applicationContext)
                val start=SystemClock.elapsedRealtime()
                var notified=start
                val bytes=OsmStore.mapBytes.get()
                var width=2
                var done=0
                var errors=0
                var pending=t.keys.distinct()
                for(pass in 0..1){
                    val retry=mutableListOf<Long>()
                    var cursor=0
                    while(cursor<pending.size && !t.paused && errors<6){
                        ensureActive()
                        val batch=pending.subList(cursor,minOf(cursor+width,pending.size))
                        cursor+=batch.size
                        val bad=coroutineScope{batch.map{key->async{
                            val ok=if(t.dir==null)OsmStore.bookTile(key,true) else OsmStore.areaTile(key,t.dir,t.mode)
                            if(ok)null else key
                        }}.awaitAll().filterNotNull()}
                        retry+=bad
                        done+=batch.size-bad.size
                        errors=if(bad.size==batch.size)errors+bad.size else 0
                        width=if(bad.isEmpty())minOf(width+1,4) else 1
                        val now=SystemClock.elapsedRealtime()
                        val elapsed=maxOf(1L,now-start)
                        t.percent=done*100/t.keys.size
                        val eta=if(done==0)"估算中" else "约 ${1+elapsed*(t.keys.size-done)/done/1000} 秒"
                        t.label="${t.percent}% · $done/${t.keys.size} · ${(OsmStore.mapBytes.get()-bytes)*1000/elapsed/1024} KB/s · $eta"
                        if(now-notified>=1000){nm.notify(224,note(t));notified=now}
                        if(bad.isNotEmpty())delay(1200)
                    }
                    if(retry.isEmpty()||t.paused||errors>=6)break
                    pending=retry
                }
            }catch(e:Exception){android.util.Log.w("Offline","地图下载中断",e)}finally{
                withContext(NonCancellable+Dispatchers.Main){
                    if(current===t){current=null;stopForeground(STOP_FOREGROUND_REMOVE);stopSelf(startId)}
                }
            }
        }
        return START_NOT_STICKY
    }
    override fun onDestroy(){scope.cancel();super.onDestroy()}
}
