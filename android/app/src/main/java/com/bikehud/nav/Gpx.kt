package com.bikehud.nav

import java.io.*
import javax.xml.parsers.SAXParserFactory
import org.xml.sax.*
import org.xml.sax.helpers.DefaultHandler
import kotlin.math.*

internal object Gpx {
    // Keep independent segments separate. GPX coordinates are WGS84.
    fun parse(file: File): List<List<LatLng>> {
        require(file.length() in 1..12582912) { "请选择 12 MB 以内的 GPX" }
        val xml=file.readText(Charsets.UTF_8)
        require(!xml.contains("<!DOCTYPE",true) && !xml.contains("<!ENTITY",true) && !xml.contains(0.toChar())) { "仅支持无外部声明的 UTF-8 GPX" }
        val tracks=mutableListOf<List<LatLng>>()
        val routes=mutableListOf<List<LatLng>>()
        var cur=mutableListOf<LatLng>()
        var count=0
        val stack=mutableListOf<String>()
        val handler=object: DefaultHandler(){
            override fun resolveEntity(publicId:String?,systemId:String?):InputSource = throw SAXException("不支持外部引用")
            override fun startElement(uri:String,localName:String,qName:String,a:Attributes){
                val tag=localName.ifEmpty{qName.substringAfter(':')}
                require(stack.size<64 && (stack.isNotEmpty() || tag=="gpx")){"文件不是 GPX"}
                stack.add(tag)
                when(stack.size){
                    2 -> if(tag=="rte")cur=mutableListOf()
                    3 -> if(stack[1]=="trk" && tag=="trkseg")cur=mutableListOf()
                }
                if(!(stack.size==4 && stack[1]=="trk" && stack[2]=="trkseg" && tag=="trkpt") &&
                   !(stack.size==3 && stack[1]=="rte" && tag=="rtept"))return
                require(++count<=80000){"轨迹点超过 8 万，请先精简"}
                val x=a.getValue("lon")?.toDoubleOrNull() ?: Double.NaN
                val y=a.getValue("lat")?.toDoubleOrNull() ?: Double.NaN
                require(x in -180.0..180.0 && y in -85.0..85.0){"坐标缺失或超出地图范围"}
                val p=Geo.wgsToGcj(x,y)
                if(cur.lastOrNull()!=p)cur.add(p)
            }
            override fun endElement(uri:String,localName:String,qName:String){
                val tag=stack.removeAt(stack.lastIndex)
                if(cur.size<2)return
                if(stack.size==2 && stack[1]=="trk" && tag=="trkseg")tracks.add(cur)
                if(stack.size==1 && tag=="rte")routes.add(cur)
            }
        }
        SAXParserFactory.newInstance().apply{isNamespaceAware=true}.newSAXParser()
            .parse(InputSource(StringReader(xml.removePrefix("\uFEFF"))),handler)
        return tracks.ifEmpty{routes}.also{require(it.isNotEmpty()){"未找到有效轨迹段或路线点"}}
    }

    fun build(points:List<LatLng>):RideRoute{
        val dist=mutableListOf(0.0)
        for(i in 1 until points.size){
            val a=points[i-1];val b=points[i]
            val d=Geo.haversine(a.lng,a.lat,b.lng,b.lat)
            require(d<=5000){"相邻点相距超过 5 公里，请导入详细轨迹"}
            dist.add(dist.last()+d)
        }
        require(dist.last() in 5.0..1500000.0){"单段里程需在 5 米至 1500 公里之间"}
        fun angle(i:Int,j:Int):Double{
            val a=points[i];val b=points[j]
            return Math.toDegrees(atan2((b.lng-a.lng)*cos(Math.toRadians(a.lat)),b.lat-a.lat))
        }
        val steps=mutableListOf<RideStep>()
        var l=0;var r=1;var last=0.0
        for(i in 1 until points.lastIndex){
            while(l+1<i && dist[i]-dist[l+1]>=16)l++
            r=max(r,i+1)
            while(r<points.lastIndex && dist[r]-dist[i]<16)r++
            val delta=(angle(i,r)-angle(l,i)+540)%360-180
            if(abs(delta)<50 || dist[i]-last<28 || dist.last()-dist[i]<12)continue
            val m=if(abs(delta)>155)6 else if(delta<0)2 else 3
            steps.add(RideStep("",when(m){2->"左转";3->"右转";else->"掉头"},last,dist[i],m,i))
            last=dist[i]
        }
        steps.add(RideStep("","直行",last,dist.last(),1,points.lastIndex))
        return RideRoute(dist.last(),0.0,points,dist,steps)
    }
}
