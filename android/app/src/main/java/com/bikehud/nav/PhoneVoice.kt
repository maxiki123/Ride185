package com.bikehud.nav
import android.content.Context
import android.speech.tts.TextToSpeech
import android.os.Bundle
import android.media.AudioAttributes

class PhoneVoice(private val ctx:Context){
    private val prefs=ctx.getSharedPreferences("voice224",0)
    val mode get()=prefs.getInt("mode",1)
    val level get()=prefs.getInt("level",1)
    val interval get()=prefs.getInt("km",5)
    private var engine:TextToSpeech?=null
    @Volatile private var ready=false
    private var pending:String?=null
    @Volatile var problem:String?=null
    val busy get()=engine?.isSpeaking==true
    fun start(){
        if(mode!=2 || engine!=null)return
        problem=null
        engine=TextToSpeech(ctx){result->
            val t=engine?:return@TextToSpeech
            val voice=t.voices?.filter{it.locale.language=="zh" && !it.isNetworkConnectionRequired && "notInstalled" !in it.features.orEmpty()}?.maxByOrNull{it.quality+if(it.locale.country=="CN")1000 else 0}
            if(result!=0 || voice==null || t.setVoice(voice)!=0)problem="请安装手机离线中文语音包"
            else {t.setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build())
                ready=true;pending?.let{say(it)};pending=null
            }
        }
    }
    fun say(text:String){
        if(mode!=2||problem!=null)return
        if(!ready){pending=text;return}
        val b=Bundle().apply{putFloat(TextToSpeech.Engine.KEY_PARAM_VOLUME,prefs.getInt("vol",6)/9f)}
        engine?.speak(text,TextToSpeech.QUEUE_FLUSH,b,"ride")
    }
    fun halt(){engine?.stop()}
    fun stop(){ready=false;pending=null;engine?.shutdown();engine=null}
}
