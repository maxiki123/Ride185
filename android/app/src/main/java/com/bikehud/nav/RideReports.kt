package com.bikehud.nav

import android.widget.*
import android.view.View
import androidx.appcompat.app.AlertDialog
import kotlinx.coroutines.*
import java.io.File
import java.nio.*
import java.time.*
import java.time.format.DateTimeFormatter

internal class RideReports(val ctx:MainActivity,val scope:CoroutineScope,val export:(String)->Unit){
    data class Fix(val t:Int,val p:LatLng,val speed:Float,val alt:Float,val utc:Int)
    data class Trip(val file:File,val points:List<Fix>,val meters:Double,val seconds:Int,val moving:Int,val climb:Double)
    private fun read(file:File):Trip {
        val pts=mutableListOf<Fix>()
        var m=0.0;var seconds=0;var moving=0;var up=0.0
        val buf=ByteBuffer.wrap(file.readBytes()).order(ByteOrder.LITTLE_ENDIAN)
        var level=Float.NaN
        while(buf.remaining()>=32){
            val t=buf.int;val p=LatLng(buf.int/1e7,buf.int/1e7)
            val v=buf.float;val h=buf.float;val acc=buf.float;buf.float;val utc=buf.int
            if(acc>40)continue
            val old=pts.lastOrNull()
            if(old!=null){
                val dt=t-old.t
                if(dt in 1..10000){
                    val d=Geo.haversine(old.p.lng,old.p.lat,p.lng,p.lat)
                    seconds+=dt
                    if(d<dt*.035 && (v>=2 || (!v.isFinite() && d>=3))){
                        m+=d;moving+=dt
                    }
                }
            }
            if(h.isFinite() && (!level.isFinite() || kotlin.math.abs(h-level)>=4)){
                if(h>level)up+=h-level
                level=h
            }
            pts.add(Fix(t,p,v,h,utc))
        }
        return Trip(file,pts,m,seconds/1000,moving/1000,up)
    }
    fun open(file:File?=null,panel:BluePage?=null):Job=scope.launch{
        if(file!=null){detail(withContext(Dispatchers.IO){read(file)});return@launch}
        val files=File(ctx.noBackupFilesDir,"tracks").listFiles()?.filter{it.extension=="trk" && it.length()>=32}?.sortedByDescending{it.lastModified()}.orEmpty()
        val now=LocalDate.now()
        var week=0.0;var month=0.0
        val rows=withContext(Dispatchers.IO){files.map{
            val t=read(it)
            val date=Instant.ofEpochMilli(it.lastModified()).atZone(ZoneId.systemDefault())
            if(date.toLocalDate()>=now.minusDays(now.dayOfWeek.value.toLong()-1))week+=t.meters
            if(YearMonth.from(date)==YearMonth.from(now))month+=t.meters
            Triple(date.format(DateTimeFormatter.ofPattern(if(date.year==now.year)"MM月dd日" else "yyyy年MM月dd日")),date.format(DateTimeFormatter.ofPattern("HH:mm")),t.meters)
        }}
        if(panel==null || panel.parent==null)return@launch
        panel.totals(week,month)
        if(rows.isEmpty())panel.heading("还没有骑行记录")
        rows.indices.groupBy{rows[it].first}.forEach{(day,ids)->
            panel.heading(day)
            val group=panel.group()
            ids.forEach{i->
                val (_,time,m)=rows[i]
                panel.row(group,if(m>0)R.drawable.blue_bike else R.drawable.blue_route,time,"%.2f km".format(m/1000)){open(files[i])}
            }
        }
    }
    private fun detail(t:Trip){
        val body=LinearLayout(ctx).apply{orientation=1}
        fun label(s:String){body.addView(TextView(ctx).apply{text=s;textSize=17f;setPadding(44,18,36,18)})}
        val pts=t.points
        if(pts.size>=2)body.addView(Books.Outline(ctx,pts.map{it.p}),-1,(ctx.resources.displayMetrics.density*195).toInt())
        fun clock(n:Int)="%02d:%02d:%02d".format(n/3600,n/60%60,n%60)
        if(pts.size<2)label("有效定位点不足，无法生成完整轨迹")
        else{
            label("%.2f km".format(t.meters/1000)+"   ·   "+clock(t.seconds)+"\n移动时间  "+clock(t.moving))
            if(t.moving>0)label("均速 %.1f km/h".format(t.meters*3.6/t.moving))
            fun graph(title:String,values:List<Float>){
                val v=values.filter{it.isFinite()}
                if(v.size<2)return
                label(title+"   %.1f".format(v.max()))
                body.addView(object:View(ctx){
                    override fun onDraw(c:android.graphics.Canvas){
                        val paint=android.graphics.Paint(1).apply{color=0xff199cba.toInt();strokeWidth=4f}
                        val lo=v.min();val range=(v.max()-lo).coerceAtLeast(1f)
                        fun x(i:Int)=42f+(width-84f)*i/v.lastIndex
                        fun y(i:Int)=height-12f-(height-24f)*(v[i]-lo)/range
                        for(i in 1..v.lastIndex)c.drawLine(x(i-1),y(i-1),x(i),y(i),paint)
                    }
                },-1,(ctx.resources.displayMetrics.density*82).toInt())
            }
            graph("速度 km/h · 极速",pts.map{it.speed})
            graph("海拔 m · 累计爬升 %.0f m · 最高".format(t.climb),pts.map{it.alt})
        }
        val d=AlertDialog.Builder(ctx).setTitle("骑行复盘").setView(ScrollView(ctx).apply{addView(body)}).setPositiveButton("完成",null)
        if(pts.size>=2)d.setNeutralButton("导出 GPX"){_,_->scope.launch{
            export(withContext(Dispatchers.Default){buildString{
                append("""<gpx version="1.1" creator="Ride185" xmlns="http://www.topografix.com/GPX/1/1"><trk><trkseg>""")
                pts.forEachIndexed{i,f->
                    if(i>0 && f.t-pts[i-1].t>10000)append("</trkseg><trkseg>")
                    val p=Geo.gcjToWgs(f.p.lng,f.p.lat)
                    append("""<trkpt lat="${p.lat}" lon="${p.lng}">""")
                    if(f.alt.isFinite())append("<ele>${f.alt}</ele>")
                    append("<time>${Instant.ofEpochSecond(f.utc.toLong())}</time></trkpt>")
                }
                append("</trkseg></trk></gpx>")
            }})
        }}
        d.show()
    }
}
