package com.bikehud.nav

import androidx.appcompat.app.AlertDialog
import android.content.Context
import android.widget.*
import kotlinx.coroutines.*
import java.io.File
import kotlin.math.*

internal data class Region(val name:String,val center:LatLng,val side:Int){
    init{require(side in 2..60 && center.lat in -80.0..80.0 && center.lng in -179.0..179.0)}
    val cells by lazy{
        val count=ceil(side/1.6).toInt()
        val spacing=side*1000.0/count
        val kx=111320*cos(Math.toRadians(center.lat))
        List(count*count){i->
            LatLng(center.lng+(i%count-(count-1)/2.0)*spacing/kx,
                   center.lat+(i/count-(count-1)/2.0)*spacing/110540)
        }
    }
    val keys by lazy{cells.flatMap{MapVec.requiredKeys(it,1700.0)}.distinct()}
    val code get()="${Geo.e7(center.lng)}_${Geo.e7(center.lat)}_$side"
    fun folder(ctx:Context)=File(ctx.noBackupFilesDir,"areas4/$code")
    fun save(ctx:Context){
        val dir=folder(ctx);dir.mkdirs()
        File(dir,"region").writeText(listOf(center.lng,center.lat,side,name).joinToString("\n"))
        OsmStore.reloadAreas()
    }
    companion object{
        fun saved(ctx:Context)=File(ctx.noBackupFilesDir,"areas4").listFiles().orEmpty().mapNotNull{d->
            runCatching{
                val a=File(d,"region").readLines()
                Region(a[3],LatLng(a[0].toDouble(),a[1].toDouble()),a[2].toInt()).takeIf{it.code==d.name}
            }.getOrNull()
        }
    }
}

internal class AreaMenu(private val ctx:Context,private val scope:CoroutineScope,
                       private val routes:()->Unit,private val location:()->LatLng?,private val export:(Region)->Unit){
    private fun toast(s:String)=Toast.makeText(ctx,s,Toast.LENGTH_LONG).show()
    fun show(){
        OsmStore.init(ctx)
        val list=Region.saved(ctx)
        val items=listOf("＋  按城市下载","＋  自定义区域")+list.map{
            val bytes=it.folder(ctx).listFiles().orEmpty().sumOf{f->f.length()}
            "${it.name} · ${it.side} × ${it.side} km · %.1f MB".format(bytes/1048576.0)
        }
        AlertDialog.Builder(ctx).setTitle("离线地图").setItems(items.toTypedArray()){_,i->
            if(i<2)create(i==0) else detail(list[i-2])
        }.setNeutralButton("路书沿途地图"){_,_->routes()}.setNegativeButton("关闭",null).show()
    }
    private fun create(byCity:Boolean){
        val layout=LinearLayout(ctx).apply{orientation=LinearLayout.VERTICAL;setPadding(44,16,44,8)}
        fun field(h:String)=EditText(ctx).apply{hint=h;isSingleLine=true;layout.addView(this)}
        val city=field(if(byCity)"城市名称，如合肥市" else "地点或经度,纬度（留空用当前位置）")
        val side=field("正方形边长 2–60 公里").apply{inputType=2;setText(if(byCity)"30" else "10")}
        layout.addView(TextView(ctx).apply{text="留空使用当前位置。地名搜索需要高德 Web Key 和网络。坐标使用高德 GCJ-02。范围按中心点计算，不按行政边界。"})
        AlertDialog.Builder(ctx).setTitle("选择下载范围").setView(layout).setNegativeButton("取消",null)
            .setPositiveButton("查看范围"){_,_->
                val s=city.text.toString().trim().replace('，',',')
                val km=side.text.toString().toIntOrNull()?:0
                scope.launch{
                    try{
                        require(!byCity || s.isNotBlank()){"请填写城市名称"}
                        require(km in 2..60){"边长请输入 2–60 公里"}
                        val center=when{
                            s.isBlank()->requireNotNull(location()){"请先定位或输入地名"}
                            s.contains(',')->LatLng(s.substringBefore(',').toDouble(),s.substringAfter(',').toDouble())
                            else->withContext(Dispatchers.IO){
                                val key=Prefs.amapKey(ctx)
                                require(key.isNotBlank()){"请配置高德 Web Key 或输入坐标"}
                                Amap.geocode(key,s)
                            }
                        }
                        detail(Region(s.ifBlank{"当前位置"},center,km))
                    }catch(e:Exception){toast(e.message?:"无法确定地点")}
                }
            }.show()
    }
    private fun detail(r:Region){
        val dir=r.folder(ctx)
        val layout=LinearLayout(ctx).apply{orientation=LinearLayout.VERTICAL;setPadding(42,16,42,16)}
        val status=TextView(ctx).apply{text="正在计算范围…";layout.addView(this)}
        val info="中心 %.5f, %.5f\n%d × %d km · %d 个码表分区\n".format(r.center.lng,r.center.lat,r.side,r.side,r.cells.size)
        val taskId=dir.absolutePath
        var worker:Job?=null
        val dialog=AlertDialog.Builder(ctx).setTitle(r.name).setView(ScrollView(ctx).apply{addView(layout)}).setNegativeButton("返回",null).create()
        fun button(title:String,action:()->Unit)=Button(ctx).apply{text=title;setOnClickListener{action()};layout.addView(this)}
        lateinit var download:Button
        lateinit var refresh:Button
        lateinit var send:Button
        lateinit var remove:Button
        fun load(mode:Int){
            if(worker?.isActive==true){MapDownload.current?.takeIf{it.id==taskId}?.pause();download.isEnabled=false;worker?.cancel();return}
            download.text=if(mode==0)"检查中" else "暂停"
            download.isEnabled=mode!=0;refresh.isEnabled=false;send.isEnabled=false;remove.isEnabled=false
            worker=scope.launch{
                var ok=0;var bytes=0L
                try{
                    val keys=withContext(Dispatchers.IO){if(mode!=0)r.save(ctx);r.keys}
                    val active=MapDownload.current?.takeIf{it.id==taskId}
                    val task=active?:if(mode!=0)MapDownload.begin(ctx,MapDownload.Task(taskId,keys.toList(),dir,mode)) else null
                    if(task!=null){
                        download.isEnabled=true;download.text="暂停下载"
                        MapDownload.observe(task){status.text=it+"\n可离开此页，后台继续下载"}
                    }
                    withContext(Dispatchers.IO){
                        for(key in keys){
                            ensureActive()
                            if(OsmStore.areaTile(key,dir,0)){ok++;bytes+=File(dir,"$key.bin").length()}
                        }
                    }
                    send.isEnabled=ok==keys.size
                    status.text=info+"底图 $ok / ${keys.size} 块 · %.1f MB".format(bytes/1048576.0)+
                        if(send.isEnabled)"\n已就绪，可导出 CITY.bhm" else if(mode==0)"\n下载后可在自由骑行和路书中使用" else "\n未完成，可重试。"+OsmStore.lastError.take(54)
                }catch(e:CancellationException){status.text=info+"已暂停，重新下载可复用已有地图";throw e}
                catch(e:Exception){status.text=info+(e.message?:"地图处理失败")}
                finally{
                    download.isEnabled=true;download.text="下载或继续"
                    refresh.isEnabled=dir.exists();remove.isEnabled=dir.exists() && MapDownload.current?.id!=taskId
                }
            }
        }
        download=button("下载或继续"){load(1)}
        refresh=button("联网更新现有地图"){load(2)}
        send=button("导出 CITY.bhm"){dialog.dismiss();export(r)}
        remove=button("删除这个区域"){
            if(MapDownload.current?.id==taskId)return@button
            AlertDialog.Builder(ctx).setMessage("删除手机上这个区域的离线底图？保留独立的路书文件。")
                .setNegativeButton("取消",null).setPositiveButton("删除"){_,_->dialog.dismiss();scope.launch{
                    val ok=withContext(Dispatchers.IO){dir.deleteRecursively().also{OsmStore.reloadAreas()}}
                    toast(if(ok)"已删除" else "未能完整删除")
                }}.show()
        }
        dialog.setOnDismissListener{worker?.cancel()}
        dialog.show();load(0)
    }
}
