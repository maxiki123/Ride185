package com.bikehud.nav

import androidx.appcompat.app.AlertDialog
import android.content.Context
import android.graphics.*
import android.net.Uri
import android.view.View
import android.widget.*
import kotlinx.coroutines.*
import java.io.File
import java.io.DataInputStream
import java.util.UUID

internal class Books(private val ctx:Context,private val scope: CoroutineScope,
                    private val pick:()->Unit,private val export:(RideRoute)->Unit,private val start:(RideRoute)->Unit,private val simulate:(RideRoute,Boolean)->Unit){
    private val folder=File(ctx.noBackupFilesDir,"books").apply{mkdirs()}
    private fun toast(t:String)=Toast.makeText(ctx,t,Toast.LENGTH_LONG).show()
    private fun runIO(job:suspend ()->Unit)=scope.launch{
        try{job()}catch(e:CancellationException){throw e}
        catch(e:Exception){toast(if(e is IllegalArgumentException)e.message?:"无法读取" else "读取失败，请检查 GPX 文件或存储空间")}
    }
    fun listBlue(panel:BluePage)=runIO{
        panel.action("＋  导入 GPX 文件"){pick()}
        panel.heading("我的路书")
        val (files,bytes)=withContext(Dispatchers.IO){
            OsmStore.init(ctx)
            folder.listFiles().orEmpty().filter{it.isFile && it.extension.equals("gpx",true)}.sortedByDescending{it.lastModified()} to OsmStore.bookBytes()
        }
        if(panel.parent==null)return@runIO
        if(files.isEmpty())panel.add(panel.label("导入 GPX 后可在这里查看路线",14,panel.color(R.color.muted)))
        val holders=files.map{panel.group()}
        panel.heading("模拟骑行")
        val group=panel.group()
        panel.row(group,R.drawable.blue_voice,"左右转试听"){demoChoice(1)}
        panel.row(group,R.drawable.blue_bike,"湖湾 1 小时"){demoChoice(2)}
        panel.row(group,R.drawable.blue_chart,"模拟记录与复盘"){history()}
        panel.add(panel.label("路书底图  %.1f MB   ·   清理".format(bytes/1048576.0),14,panel.blue).apply{
            gravity=17;minimumHeight=panel.dp(48);setOnClickListener{clearBlue(panel)}
        })
        files.forEachIndexed{i,file->
            if(panel.parent==null)return@runIO
            val summary=withContext(Dispatchers.IO){runCatching{
                val parts=Gpx.parse(file)
                val distance=parts.sumOf{points->points.indices.drop(1).sumOf{n->
                    val u=points[n-1];val v=points[n];Geo.haversine(u.lng,u.lat,v.lng,v.lat)
                }}
                val main=parts.maxBy{it.size}
                val preview=main.filterIndexed{n,_->n%((main.size+399)/400).coerceAtLeast(1)==0 || n==main.lastIndex}
                preview to "%.2f km".format(distance/1000)
            }.getOrNull()}
            val name=file.nameWithoutExtension.let{if(it.length>37 && it[36]=='-')it.drop(37) else it}
            panel.row(holders[i],R.drawable.blue_route,name,summary?.second?:"无法读取轨迹",summary?.let{Outline(ctx,it.first)}){open(file)}
        }
    }
    private fun demoChoice(i:Int){
            when(i){
                0->pick()
                1->simulate(Gpx.build(listOf(LatLng(117.32,31.76),LatLng(117.32,31.763),LatLng(117.316,31.763),LatLng(117.316,31.766),LatLng(117.32,31.766))),false)
                2->runIO{
                    val ride=withContext(Dispatchers.IO){
                        val f=File.createTempFile("demo",".gpx",ctx.cacheDir)
                        try{ctx.assets.open("demo225.gpx").use{input->f.outputStream().use{input.copyTo(it)}}
                            Gpx.build(Gpx.parse(f).single())
                        }finally{f.delete()}
                    }
                    simulate(ride,true)
                }
            }
    }
    private fun clearBlue(panel:BluePage){
            AlertDialog.Builder(ctx).setMessage("清除独立路书底图？保留城市地图、GPX 和骑行记录。").setNegativeButton("取消",null)
                .setPositiveButton("删除"){_,_->runIO{withContext(Dispatchers.IO){OsmStore.clearBooks()};toast("已清除离线底图");panel.a.refreshBooks()}}.show()
    }
    fun importFile(uri:Uri)=runIO{
        val result=withContext(Dispatchers.IO){
            val resolver=ctx.contentResolver
            val title=resolver.query(uri,arrayOf("_display_name"),null,null,null)?.use{if(it.moveToFirst())it.getString(0) else null}
            val name=title?.substringBeforeLast('.')?.replace('/','_')?.take(50)?.ifBlank{null}?:"轨迹"
            val tmp=File.createTempFile("import", ".tmp",folder)
            try{
                requireNotNull(resolver.openInputStream(uri)).use{input->tmp.outputStream().use{out->
                    val buf=ByteArray(32768);var total=0
                    while(true){val n=input.read(buf);if(n<0)break;total+=n;require(total<=12582912){"文件超过 12 MB"};out.write(buf,0,n)}
                }}
                val parts=Gpx.parse(tmp)
                val file=File(folder,"${UUID.randomUUID()}-$name.gpx")
                check(tmp.renameTo(file))
                file to parts
            }finally{tmp.delete()}
        }
        (ctx as? MainActivity)?.refreshBooks()
        choose(result.first,result.second)
    }
    private fun open(f:File)=runIO{choose(f,withContext(Dispatchers.IO){Gpx.parse(f)})}
    private fun choose(f:File,parts:List<List<LatLng>>){
        if(parts.size==1)preview(f,parts[0])
        else AlertDialog.Builder(ctx).setTitle("选择轨迹段").setItems(parts.mapIndexed{i,p->"第 ${i+1} 段 · ${p.size} 点"}.toTypedArray()){_,i->preview(f,parts[i])}.show()
    }
    private fun preview(f:File,p:List<LatLng>):Job=runIO{
        val (route,keys)=withContext(Dispatchers.Default){
            val ride=Gpx.build(p)
            ride to SdBook.requiredKeys(ride,MapVec.Options(Prefs.poiMask(ctx),Prefs.buildings(ctx)))
        }
        OsmStore.init(ctx)
        val density=ctx.resources.displayMetrics.density
        val content=LinearLayout(ctx).apply{orientation=LinearLayout.VERTICAL;setPadding((20*density).toInt(),0,(20*density).toInt(),0)}
        fun label(s:String)=TextView(ctx).apply{text=s;textSize=15f;content.addView(this)}
        fun button(s:String,action:()->Unit)=Button(ctx).apply{text=s;setOnClickListener{action()};content.addView(this)}
        val dialog=AlertDialog.Builder(ctx).setTitle(f.nameWithoutExtension.drop(37)).setView(ScrollView(ctx).apply{addView(content)}).setNegativeButton("返回",null).create()
        content.addView(Outline(ctx,p),-1,(184*density).toInt())
        label("%.2f km · %d 点 · 绿起红终".format(route.distanceM/1000,p.size))
        label("转向由轨迹估算，偏航时保留原路线。")
        label("路书可直接导航。下载底图后，码表还可显示沿途道路。")
        val status=label("正在检查沿途底图…")
        val taskId="book:"+keys.hashCode()
        var worker:Job?=null
        lateinit var download:Button
        lateinit var send:Button
        fun load(fetch:Boolean,thenExport:Boolean=false){
            val running=worker
            if(running?.isActive==true){
                MapDownload.current?.takeIf{it.id==taskId}?.pause()
                running.cancel()
                download.text="继续下载"
                send.isEnabled=true
                status.append(" · 已暂停")
                return
            }
            download.isEnabled=fetch
            download.text=if(fetch)"暂停下载" else "正在检查"
            send.isEnabled=false
            worker=scope.launch{
                var count=0
                try{
                    val active=MapDownload.current?.takeIf{it.id==taskId}
                    val task=active?:if(fetch)MapDownload.begin(ctx,MapDownload.Task(taskId,keys.toList(),null,1)) else null
                    if(task!=null){
                        download.isEnabled=true;download.text="暂停下载"
                        MapDownload.observe(task){status.text=it+"\n可离开此页，后台继续下载"}
                    }
                    withContext(Dispatchers.IO){
                        for(key in keys){
                            ensureActive()
                            if(OsmStore.bookTile(key,false))count++
                        }
                    }
                    val shared=withContext(Dispatchers.IO){OsmStore.sharedAreaCount(keys)}
                    val complete=count==keys.size
                    status.text="沿途底图 $count / ${keys.size} · "+when{
                        complete -> "已就绪"
                        !fetch -> "还缺 ${keys.size-count} 块"
                        else -> "未完成，已保存的无需重下。"+OsmStore.lastError.take(65).ifBlank{"请检查网络与存储空间"}
                    }
                    if(shared>0)status.append("\n已复用区域地图 $shared 块")
                    download.text=if(complete)"重新检查底图" else "补下载沿途底图"
                    if(thenExport && complete && dialog.isShowing && (ctx as? android.app.Activity)?.let{!it.isFinishing && !it.isDestroyed && (it as? androidx.lifecycle.LifecycleOwner)?.lifecycle?.currentState?.isAtLeast(androidx.lifecycle.Lifecycle.State.RESUMED)==true}==true){dialog.dismiss();export(route)}
                }catch(e:CancellationException){throw e}
                catch(e:Exception){status.text="底图处理失败，请检查网络和存储空间";download.text="重试"}
                finally{
                    download.isEnabled=true;send.isEnabled=true
                }
            }
        }
        download=button("检查沿途底图"){load(true)}
        send=button("补齐并导出码表 SD 卡地图包"){load(true,true)}
        load(false)
        button("反向预览"){dialog.dismiss();preview(f,p.reversed())}
        button("模拟骑行 · 从起点出发"){dialog.dismiss();simulate(route,false)}
        button("按此路书导航"){dialog.dismiss();start(route)}
        button("删除路书"){
            AlertDialog.Builder(ctx).setMessage("删除手机内的路书副本？").setNegativeButton("取消",null).setPositiveButton("删除"){_,_->if(f.delete())dialog.dismiss()}.show()
        }
        dialog.setOnDismissListener{worker?.cancel()}
        dialog.show()
    }
    private fun history(){
        val files=File(ctx.noBackupFilesDir,"simulations").listFiles().orEmpty().filter{it.extension=="sim"}.sortedByDescending{it.name}
        if(files.isEmpty()){toast("模拟骑行到达终点后，复盘会保存在这里");return}
        val fmt=java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss",java.util.Locale.CHINA)
        AlertDialog.Builder(ctx).setTitle("模拟记录 · 单独保存").setItems(files.map{fmt.format(java.util.Date(it.lastModified()))}.toTypedArray()){_,i->review(files[i])}.show()
    }
    fun review(file:File)=runIO{
        val (stats,points,lake)=withContext(Dispatchers.IO){
            DataInputStream(file.inputStream().buffered()).use{r->
                val km=r.readDouble()/1000;val sec=r.readDouble();val peak=r.readDouble()
                val n=kotlin.math.round(sec).toInt()
                val line="%.2f km   ·   %02d:%02d:%02d\n均速 %.1f   ·   极速 %.1f km/h".format(km,n/3600,n/60%60,n%60,km*3600/sec,peak)
                Triple(line,List(r.readInt()){LatLng(r.readDouble(),r.readDouble())},r.readBoolean())
            }
        }
        val layout=LinearLayout(ctx).apply{orientation=LinearLayout.VERTICAL}
        layout.addView(Outline(ctx,points),-1,(205*ctx.resources.displayMetrics.density).toInt())
        layout.addView(TextView(ctx).apply{text=stats+"\n绿起红终 · 不计入真实骑行";textSize=17f;setPadding(36,28,36,24)})
        AlertDialog.Builder(ctx).setTitle("模拟骑行完成").setView(layout).setPositiveButton("完成",null)
            .setNeutralButton("再次模拟"){_,_->simulate(Gpx.build(points),lake)}.show()
    }
    class Outline(c:Context,val pts:List<LatLng>):View(c){
        private val paint=Paint(Paint.ANTI_ALIAS_FLAG)
        override fun onDraw(canvas:Canvas){
            val x=pts.minOf{it.lng};val y=pts.maxOf{it.lat}
            val k=kotlin.math.cos(Math.toRadians(y))
            val w=(pts.maxOf{it.lng}-x)*k;val h=y-pts.minOf{it.lat}
            val scale=minOf(width*.84/w.coerceAtLeast(1e-9),height*.8/h.coerceAtLeast(1e-9))
            fun px(a:LatLng)=(width*.5+(k*(a.lng-x)-w*.5)*scale).toFloat()
            fun py(a:LatLng)=(height*.5+(y-a.lat-h*.5)*scale).toFloat()
            canvas.drawColor(0xff101b28.toInt())
            paint.color=0xff66c7ff.toInt();paint.style=Paint.Style.STROKE;paint.strokeWidth=5f
            val path=Path()
            pts.forEachIndexed{i,a->if(i==0)path.moveTo(px(a),py(a))else path.lineTo(px(a),py(a))}
            canvas.drawPath(path,paint)
            paint.style=Paint.Style.FILL
            paint.color=0xff42ea97.toInt();canvas.drawCircle(px(pts.first()),py(pts.first()),16f,paint)
            paint.color=0xffff635d.toInt();canvas.drawCircle(px(pts.last()),py(pts.last()),10f,paint)
        }
    }
}
