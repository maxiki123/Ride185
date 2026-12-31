package com.bikehud.nav

import android.view.*
import android.widget.*
import android.graphics.drawable.*
import android.content.res.ColorStateList

internal class BluePage(val a:MainActivity,val index:Int):LinearLayout(a) {
    val body=LinearLayout(a).apply{orientation=VERTICAL}
    fun dp(v:Int)=(resources.displayMetrics.density*v+.5f).toInt()
    fun color(id:Int)=a.getColor(id)
    val blue=color(R.color.accent)
    fun shape(c:Int,r:Int=18)=GradientDrawable().apply{cornerRadius=dp(r).toFloat();setColor(c)}
    fun label(t:String,size:Int=16,c:Int=color(R.color.text),bold:Boolean=false)=TextView(a).apply{
        text=t;textSize=size.toFloat();setTextColor(c);if(bold)setTypeface(null,1)
    }
    fun icon(id:Int,size:Int=24)=ImageView(a).apply{
        setImageResource(id);setColorFilter(blue);minimumHeight=dp(size);minimumWidth=dp(size)
    }
    fun add(v:View,margin:Int=12){body.addView(v,LayoutParams(-1,-2).apply{topMargin=dp(margin)})}
    fun heading(t:String)=add(label(t,15,blue,true),23)
    fun group()=LinearLayout(a).also{it.orientation=VERTICAL;it.background=shape(color(R.color.card));add(it)}
    fun row(parent:LinearLayout,id:Int,t:String,desc:String="",preview:View?=null,action:()->Unit){
        if(parent.childCount>0)parent.addView(View(a).apply{setBackgroundColor(color(R.color.divider))},LayoutParams(-1,1).apply{marginStart=dp(66)})
        val line=LinearLayout(a).apply{
            gravity=Gravity.CENTER_VERTICAL;setPadding(dp(14),dp(12),dp(14),dp(12))
            foreground=RippleDrawable(ColorStateList.valueOf(0x2777bbff),null,shape(-1))
            setOnClickListener{action()}
        }
        if(preview!=null){
            preview.background=shape(color(R.color.cell),12);preview.clipToOutline=true
            line.addView(preview,dp(82),dp(72))
        }else line.addView(icon(id).apply{setPadding(dp(8),dp(8),dp(8),dp(8));background=shape(color(R.color.cell),12)},dp(39),dp(39))
        val col=LinearLayout(a).apply{orientation=VERTICAL;setPadding(dp(13),0,dp(8),0)}
        col.addView(label(t,16,color(R.color.text),true).apply{maxLines=2;ellipsize=android.text.TextUtils.TruncateAt.END})
        if(desc.isNotBlank() && index!=2)col.addView(label(desc,14,color(R.color.muted)),LayoutParams(-1,-2).apply{topMargin=dp(5)})
        line.addView(col,LayoutParams(0,-2,1f))
        if(index==2)line.addView(label(desc,17,color(R.color.text),true).apply{setPadding(0,0,dp(12),0)})
        line.addView(label("›",24,color(R.color.muted)))
        parent.addView(line)
    }
    fun action(t:String,click:()->Unit)=add(label(t,16,-1,true).apply{
        gravity=Gravity.CENTER;minimumHeight=dp(52);setBackgroundResource(R.drawable.bg_primary);setOnClickListener{click()}
    })
    fun totals(w:Double,m:Double){
        val line=LinearLayout(a).apply{background=shape(color(R.color.card));setPadding(dp(8),dp(20),dp(8),dp(20))}
        listOf(w,m).forEachIndexed{i,d->
            if(i==1)line.addView(View(a).apply{setBackgroundColor(color(R.color.stroke))},1,-1)
            val col=LinearLayout(a).apply{orientation=VERTICAL;setPadding(dp(14),0,dp(4),0)}
            col.addView(label(if(i==0)"本周" else "本月",14,color(R.color.muted)))
            col.addView(label("%.1f km".format(d/1000),26,color(R.color.text),true).apply{setSingleLine();setAutoSizeTextTypeUniformWithConfiguration(14,26,1,2)},-1,dp(42))
            line.addView(col,LayoutParams(0,-2,1f))
        };add(line)
    }
    init {
        orientation=VERTICAL;isClickable=true;setBackgroundColor(color(R.color.bg));elevation=dp(32).toFloat()
        val head=LinearLayout(a).apply{gravity=Gravity.CENTER_VERTICAL;setPadding(dp(16),dp(8),dp(12),0)}
        if(index==3)head.addView(icon(R.drawable.blue_back).apply{contentDescription="返回";setOnClickListener{a.backBlue()}},dp(44),dp(48))
        head.addView(label(listOf("地图","路书","骑行记录","设置")[index],25,color(R.color.text),true),LayoutParams(0,-2,1f))
        if(index==1)head.addView(icon(R.drawable.blue_gear).apply{contentDescription="设置";setOnClickListener{a.openBlue(3)}},dp(48),dp(48))
        addView(head,-1,dp(70))
        body.setPadding(dp(16),0,dp(16),dp(28))
        addView(ScrollView(a).apply{addView(body)},LayoutParams(-1,0,1f))
        if(index!=3)addView(a.blueBar(index),-1,dp(84))
    }
}
