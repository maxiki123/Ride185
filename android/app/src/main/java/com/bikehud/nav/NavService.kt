package com.bikehud.nav

import android.annotation.SuppressLint
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.PowerManager
import android.os.SystemClock
import androidx.core.app.NotificationCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Calendar
import java.util.concurrent.CopyOnWriteArraySet
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

/** 给界面看的实时状态，服务写、界面读。 */
object NavState {
    @Volatile var bleText = "蓝牙未连接"
    @Volatile var navText = ""
    @Volatile var connected = false
    @Volatile var battery = -1
    @Volatile var charging = false
    @Volatile var firmware = ""
    @Volatile var boardFrames = 0
    @Volatile var mapPct = -1
    @Volatile var dlPct = -1
    @Volatile var dlText = ""
    @Volatile var mapText = ""
    @Volatile var tilesText = ""
    @Volatile var speed = 0.0
    @Volatile var hasRoute = false
    @Volatile var maneuver = 0
    @Volatile var distTurn = 0
    @Volatile var road = ""
    @Volatile var remain = 0
    @Volatile var etaMin = 0
    @Volatile var lightDist = -1
    @Volatile var lightsLeft = 0
    @Volatile var limit = 0
    @Volatile var camDist = -1
    /** 当前坡度百分点，正为上坡；127 表示还不知道。 */
    @Volatile var gradePct = 127
    @Volatile var aheadKind = 0
    @Volatile var aheadDist = -1
    @Volatile var settingsSeq = 0
    @Volatile var weather: Forecast? = null

    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val main = Handler(Looper.getMainLooper())
    @Volatile private var queued = false

    fun listen(l: () -> Unit) = listeners.add(l)
    fun unlisten(l: () -> Unit) = listeners.remove(l)

    fun changed() {
        if (queued) return
        queued = true
        main.postDelayed({
            queued = false
            listeners.forEach { it() }
        }, 60)
    }
}

class NavService : Service() {
    private val scope = CoroutineScope(Dispatchers.Default + SupervisorJob())
    private lateinit var ble: BleLink
    private lateinit var speech: PhoneVoice
    @Volatile private var voicePaused=false
    private val audioListener=android.content.SharedPreferences.OnSharedPreferenceChangeListener{_,key->
        if(key=="mode" || key=="km"){
            if(speech.mode==2)speech.start() else speech.stop()
            if(ble.ready.get())scope.launch{runCatching{ble.write(byteArrayOf(13,speech.mode.toByte(),speech.interval.toByte()),true)}}
        }
    }
    private var loop: Job? = null
    private var mapJob: Job? = null
    @Volatile private var routeJob: Job? = null
    @Volatile private var passedVia = 0
    private var featureJob: Job? = null
    private var wake: PowerManager.WakeLock? = null
    private var listening = false

    @Volatile private var destText = ""
    @Volatile private var lastLoc: Location? = null
    @Volatile private var measuredSpeed = false
    @Volatile private var speedKmh = 0.0
    @Volatile private var bearing = 0.0
    @Volatile private var route: RideRoute? = null
    @Volatile private var features: RouteFeatures? = null
    @Volatile private var driveError = ""
    @Volatile private var routeEpoch = 0
    @Volatile private var navigationId=0
    @Volatile private var simAlong = 0.0
    @Volatile private var simPoint: LatLng? = null
    @Volatile private var riderAlong = 0.0
    private var snapAlong = -1.0
    private var snapEpoch = -1
    private var matchAlong = -1.0
    private var matchEpoch = -1
    /** 这次转弯的弯心里程。还没到弯心时，不允许提示变成下一条直行。 */
    private var turnLockAlong = -1.0
    private var turnLockManeuver = 0
    private var turnLockName = ""
    private var turnLockEpoch = -1
    private var shownBearing = -1.0
    private var weatherTryAt = 0L
    @Volatile private var weatherSentAt = 0L
    private var simPosted = -1
    private var replanAt = 0L
    private var prevLoc: Location? = null

    private var frameId = (SystemClock.elapsedRealtime() and 0x7fff).toInt()
    private var mapEpoch = -1
    private var mapCenter: LatLng? = null
    private var mapAt = 0L
    private var mapRetryAt = 0L
    private var mapReady = -1
    @Volatile private var mapForce = true
    @Volatile private var terrainSupported = false
    @Volatile private var terrain: Terrain? = null
    private var terrainJob: Job? = null
    @Volatile private var terrainRetryAt = 0L
    private var mapFails = 0
    private var prefetchAt = 0L
    private var prefetchEpoch = -1
    private var routeFetchAt = 0L
    private var featureAt = 0L
    private var uiAt = 0L
    private var nightAt = 0L
    private var night = false
    @Volatile private var dlPct = 0xFF
    private var tripTotal = 0.0
    private var lastPm = 0
    private var speakEpoch = -1
    private var spokeArrive = false
    private var spokeOffAt = 0L
    private var offAnnounced = false
    private var spokenTurnAt = -1
    private var spokenBand = -1
    private var spokenCamAt = -1
    private var speakProblemPosted = false
    private var spokenStraightAt = -1
    private var straightSaidAlong = -1.0
    private var spokenGradeAt = -1
    private var spokenGradeBand = -1
    private var spokeAscent = false
    private var altAlong = -1.0
    private var altM = Double.NaN
    private var gpsGrade = 127

    private val journal by lazy { RideJournal(java.io.File(noBackupFilesDir,"tracks")) }
    private val trackIO=java.util.concurrent.Executors.newSingleThreadExecutor()
    private fun trackTask(task:()->Unit){
        if(!trackIO.isShutdown)runCatching { trackIO.execute {
            try{task()}catch(e:Exception){ android.util.Log.w("Ride185","Track IO",e);post("轨迹记录或同步失败") }
        } }
    }
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        running = true
        OsmStore.init(applicationContext)
        ble = BleLink(applicationContext, ::postBle, ::onNotify, ::onReady)
        speech = PhoneVoice(applicationContext)
        getSharedPreferences("voice224",0).registerOnSharedPreferenceChangeListener(audioListener)
        speech.start()
        startInForeground("准备导航")
        val pm = getSystemService(PowerManager::class.java)
        wake = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "bikehud:nav").apply { acquire() }
        ensureLoop()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            "ride227" -> decide(intent.getIntExtra("op",0))
            ACTION_STOP -> {
                routeJob?.cancel()
                destText = ""
                route = null
                simulating = false
                simPoint = null
                currentRide = null
                Prefs.setNavActive(this, false)
                stopSelf()
                return START_NOT_STICKY
            }
            ACTION_CONNECT -> {
                connect()
                listenLocation()
            }
            ACTION_SET -> {
                val key = intent.getIntExtra(EXTRA_KEY, 0)
                val value = intent.getIntExtra(EXTRA_VALUE, 0)
                if (key > 0) pushSetting(key, value)
            }
            ACTION_REFRESH -> mapForce = true
            ACTION_NAV, ACTION_SIM -> {
                if(intent.getBooleanExtra("book",false) && pendingBook==null){post("路书已失效，请重新选择");return START_NOT_STICKY}
                routeJob?.cancel()
                routeJob = null
                replanAt = -10000L
                passedVia = 0
                destText = intent.getStringExtra(EXTRA_DEST)?.trim().orEmpty()
                val name = intent.getStringExtra(EXTRA_NAME)?.trim().orEmpty()
                if (destText.isNotEmpty()) {
                    Prefs.setTrip(this, destText, Prefs.destNames(this), intent.action == ACTION_NAV)
                }
                simulating = intent.action == ACTION_SIM
                if(!simulating)decide(if(destText.isEmpty() && !intent.getBooleanExtra("book",false))1 else 8)
                demo=null;simPaused=false;finishAt=0L;simAlong = 0.0
                simPoint = null
                simPosted = -1
                route = null
                navigationId=if(simulating)0 else java.util.UUID.randomUUID().hashCode() or 1
                currentRide = null
                features = null
                tripTotal = 0.0
                lastPm = 0
                routeEpoch++
                val book=if(intent.getBooleanExtra("book",false))pendingBook else null
                sdId=book?.let{SdBook.id(it)}?:0
                sdIndex=-1;sdAck=0;sdSent=0;cityAckAt=0
                pendingBook=null
                if(book!=null){
                    if(simulating)demo=Simulation(book,intent.getBooleanExtra("lake",false))
                    currentRide=book;tripTotal=book.distanceM;route=book
                    mapForce=true;riderAlong=0.0
                }
                connect()
                if(!simulating || book==null)listenLocation()
                post(when {
                    simulating && book!=null -> "模拟骑行 · 从路书起点出发"
                    book!=null -> "GPX 路书导航 · %.2f km".format(book.distanceM/1000)
                    simulating -> "模拟全程：正在规划 $name"
                    destText.isEmpty() -> "自由骑行 · 正在记录"
                    name.isNotEmpty() -> "正在规划：$name"
                    else -> "正在规划"
                })
            }
            null -> {
                if (destText.isEmpty() && Prefs.navActive(this)) {
                    val saved = Prefs.destChain(this)
                    if (saved.isNotEmpty()) {
                        navigationId=java.util.UUID.randomUUID().hashCode() or 1
                        decide(8)
                        destText = saved
                        connect()
                        listenLocation()
                        post("继续上次导航")
                    }
                }
            }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        rideState=0;freeMode=false
        running = false
        getSharedPreferences("voice224",0).unregisterOnSharedPreferenceChangeListener(audioListener)
        trackIO.shutdown()
        if (::speech.isInitialized) speech.stop()
        loop?.cancel()
        mapJob?.cancel()
        terrainJob?.cancel()
        routeJob?.cancel()
        featureJob?.cancel()
        ble.disconnect()
        simulating = false
        simPoint = null
        currentRide = null
        simPaused=false
        NavState.connected = false
        NavState.bleText = "蓝牙已断开"
        NavState.hasRoute = false
        NavState.mapPct = -1
        NavState.changed()
        if (listening) {
            val lm = getSystemService(LocationManager::class.java)
            lm.removeUpdates(locationListener)
        }
        if (wake?.isHeld == true) wake?.release()
        super.onDestroy()
    }

    private fun connect() {
        if (ble.ready.get()) return
        scope.launch {
            try {
                ble.connect()
            } catch (e: Exception) {
                postBle(e.message ?: "蓝牙连接失败")
            }
        }
    }

    private fun onReady() {
        terrainSupported = false
        if(::speech.isInitialized && speech.level==3)speech.say("手机连接已恢复")
        NavState.connected = true
        mapForce = true
        weatherSentAt = 0L
        mapFails = 0
        ble.safeMode = false
        scope.launch {
            try {
                ble.write(byteArrayOf(13,speech.mode.toByte(),speech.interval.toByte()),true)
                val dirty = Prefs.boardDirty(this@NavService)
                if (dirty.isNotEmpty()) {
                    ble.write(Proto.settings(dirty), true)
                    Prefs.clearBoardDirty(this@NavService)
                }
                ble.write(Proto.askSettings(), true)
            } catch (_: Exception) {
            }
        }
        NavState.changed()
    }

    private fun pushSetting(key: Int, value: Int) {
        val v = Board.clamp(key, value)
        Prefs.setBoard(this, key, v, true)
        if (!ble.ready.get()) return
        scope.launch {
            try {
                ble.write(Proto.settings(mapOf(key to v)), true)
                Prefs.setBoard(this@NavService, key, v, false)
            } catch (_: Exception) {
            }
        }
    }

    @Volatile private var sdId=0
    @Volatile private var sdIndex=-1
    @Volatile private var sdAck=0L
    private var sdSent=0L
    @Volatile private var cityAckAt=0L
    private fun onNotify(data: ByteArray) {
        if(data.size==10 && data[0]==0x97.toByte()){
            val b=java.nio.ByteBuffer.wrap(data).order(java.nio.ByteOrder.LITTLE_ENDIAN)
            decide(data[1].toInt(),b.getInt(2),b.getInt(6));return
        }
        if(data.size==5 && data[0]==0x96.toByte()){
            val km=(data[2].toInt() and 255)+256*(data[3].toInt() and 255)
            val avg=data[4].toInt() and 255
            if(data[1].toInt()!=17)voicePaused=data[1].toInt()==13
            val msg=when(data[1].toInt()){
                12->"开始骑行";13->"骑行已暂停";14->"继续骑行";20->"骑行结束"
                17->"已骑行${km}公里"+if(avg>0&&speech.level>1)"，平均速度每小时${avg}公里" else ""
                else->return
            }
            if(!speech.busy||data[1].toInt()!=17)speech.say(msg)
            return
        }
        if(data.size==1 && data[0]==0x95.toByte()){
            cityAckAt=SystemClock.elapsedRealtime()
            return
        }
        if(data.size==7 && data[0].toInt() and 255 == 0x94){
            val b=java.nio.ByteBuffer.wrap(data).order(java.nio.ByteOrder.LITTLE_ENDIAN)
            if(b.getInt(1)==sdId && b.getShort(5).toInt()==sdIndex)sdAck=SystemClock.elapsedRealtime()
            return
        }
        when (data[0].toInt() and 0xff) {
            0x90,0x91,0x92 -> if(!simulating && data.size==9 && data[0]!=0x92.toByte() && (rideState!=5 || data[0]==0x91.toByte())){
                val request=data.copyOf()
                trackTask{
                    val packet=journal.answer(request,ble.mtu)
                    if(packet!=null && ble.ready.get())runCatching{ble.write(packet,true)}
                }
            }
            0x81 -> {
                val count = if (data.size > 1) data[1].toInt() and 0xff else 0
                val dirty = Prefs.boardDirty(this).keys
                for (i in 0 until count) {
                    val at = 2 + i * 2
                    if (at + 1 >= data.size) break
                    val k = data[at].toInt() and 0xff
                    val v = data[at + 1].toInt() and 0xff
                    if (k in Board.KEYS && k !in dirty) Prefs.setBoard(this, k, v, false)
                }
                NavState.settingsSeq++
                NavState.changed()
                UiTheme.applyLater(this)
            }
            0x82 -> if (data.size >= 7) {
                val b = data[1].toInt() and 0xff
                NavState.battery = if (b == 0xff) -1 else b
                NavState.charging = data[2].toInt() != 0
                NavState.firmware = "${data[3].toInt() and 0xff}.${data[4].toInt() and 0xff}"
                val major = data[3].toInt() and 255
                val minor = data[4].toInt() and 255
                val supported = major > 2 || (major == 2 && minor >= 5)
                if (terrainSupported != supported) {
                    terrainSupported = supported
                    mapForce = true
                }
                NavState.boardFrames = (data[5].toInt() and 0xff) or ((data[6].toInt() and 0xff) shl 8)
                NavState.changed()
            }
        }
    }

    @SuppressLint("MissingPermission")
    private fun listenLocation() {
        if (listening) return
        val lm = getSystemService(LocationManager::class.java)
        try {
            if (LocationManager.GPS_PROVIDER in lm.allProviders) {
                lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000L, 0f, locationListener, Looper.getMainLooper())
            }
            if (LocationManager.NETWORK_PROVIDER in lm.allProviders) {
                lm.requestLocationUpdates(LocationManager.NETWORK_PROVIDER, 5000L, 0f, locationListener, Looper.getMainLooper())
            }
            if ("fused" in lm.allProviders) runCatching {
                lm.requestLocationUpdates("fused", 1000L, 0f, locationListener, Looper.getMainLooper())
            }
            val seeded = listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER,"fused")
                .mapNotNull { runCatching { lm.getLastKnownLocation(it) }.getOrNull() }
                .filter { (it.latitude != 0.0 || it.longitude != 0.0) && SystemClock.elapsedRealtimeNanos()-it.elapsedRealtimeNanos in 0L..3_000_000_000L }
                .minByOrNull { if (it.hasAccuracy()) it.accuracy else 10000f }
            if (seeded != null) locationListener.onLocationChanged(seeded)
            listening = true
        } catch (e: SecurityException) {
            post("没有定位权限")
        }
    }

    private val locationListener = LocationListener { loc ->
        if(simulating && route!=null)return@LocationListener
        if (loc.latitude == 0.0 && loc.longitude == 0.0) return@LocationListener
        val prev = prevLoc
        if (prev != null && loc.provider != LocationManager.GPS_PROVIDER && prev.provider == LocationManager.GPS_PROVIDER) {
            val age = SystemClock.elapsedRealtimeNanos() - prev.elapsedRealtimeNanos
            if (age in 0..2_500_000_000L) return@LocationListener
        }
        if (loc.isFromMockProvider || (loc.hasAccuracy() && loc.accuracy>50f)) return@LocationListener
        if (prev!=null && loc.elapsedRealtimeNanos<=prev.elapsedRealtimeNanos) return@LocationListener
        measuredSpeed = false
        if (loc.hasSpeed() && loc.speed >=  0f && loc.provider == LocationManager.GPS_PROVIDER) {
            measuredSpeed = true
            speedKmh = loc.speed * 3.6
        } else if (prev != null) {
            val dt = (loc.time - prev.time) / 1000.0
            if (dt in 0.4..30.0) {
                val meters = Geo.haversine(prev.longitude, prev.latitude, loc.longitude, loc.latitude)
                measuredSpeed = true
                speedKmh = meters / dt * 3.6
            }
        }
        /* 慢速或方向精度差时 GPS 方向基本是噪声，不采用 */
        val bearingOk = Build.VERSION.SDK_INT < 26 || !loc.hasBearingAccuracy() || loc.bearingAccuracyDegrees <= 35f
        if (loc.hasBearing() && loc.provider == LocationManager.GPS_PROVIDER && loc.hasSpeed() && loc.speed > 2.0f && bearingOk) {
            bearing = loc.bearing.toDouble()
        }
        if(!loc.isFromMockProvider && !simulating && rideState in 1..8 && rideState !in listOf(2,5,7) && !(rideState==3 && pausedBefore in listOf(2,7))){
            val point=gcj(loc)
            val speed=if(measuredSpeed) speedKmh.toFloat() else Float.NaN
            val height=if(loc.hasAltitude() && (!loc.hasVerticalAccuracy() || loc.verticalAccuracyMeters<=15f))loc.altitude.toFloat() else Float.NaN
            val direction=if(loc.hasBearing() && bearingOk)loc.bearing else Float.NaN
            trackTask { journal.append((loc.elapsedRealtimeNanos/1000000L).toInt(),
                Geo.e7(point.lat),Geo.e7(point.lng),speed,height,
                if(loc.hasAccuracy())loc.accuracy else Float.NaN,direction,(loc.time/1000).toInt()) }
        }
        prevLoc = loc
        lastLoc = loc
    }

    private fun gcj(loc: Location) = Geo.wgsToGcj(loc.longitude, loc.latitude)

    private fun ensureLoop() {
        if (loop != null) return
        loop = scope.launch {
            while (isActive) {
                try {
                    tick()
                } catch (e: Exception) {
                    post(e.message ?: "导航中断")
                }
                delay(250)
            }
        }
    }

    @Volatile private var revision=0
    @Volatile private var echo=0
    @Volatile private var sent=0L
    private var pausedBefore=0
    @Synchronized private fun decide(op:Int,nonce:Int=0,base:Int=0){
        if(simulating)return
        if(nonce!=0){
            if(nonce==echo){sent=0;return}
            echo=nonce;sent=0
            if(base!=0 && base!=revision && op!=1 && op!=8 && rideState==5)return
        }
        if(op !in 1..8)return
        if(op==4 && rideState!=3 && nonce==0)return
        if(rideState==3 && op in listOf(2,6,7))return
        if(rideState==0 || rideState==5){
            if(op!=1 && op!=8)return
            startedAt=System.currentTimeMillis()
            trackTask{journal.start()}
        }
        if(op==3 && rideState==3)return
        if(op==3)pausedBefore=rideState
        if(op==1 || op==8)freeMode=op==1
        if(op==4 || op==5){
            routeJob?.cancel();featureJob?.cancel();mapJob?.cancel()
            navigationId=0;destText="";route=null;currentRide=null;features=null
            sdId=0;sdAck=0;routeEpoch++;riderAlong=0.0;mapForce=true
            NavState.hasRoute=false;Prefs.setTrip(this,"","",false)
            freeMode=op==4
            post(if(freeMode)"自由骑行 · 正在记录" else "骑行已结束")
        }
        rideState=op
        if(op==5){
            trackTask{completed=journal.finish();NavState.changed()}
        }
        revision=java.util.UUID.randomUUID().hashCode() or 1
        sent=0;NavState.changed()
    }
    @Synchronized private fun statePacket()=java.nio.ByteBuffer.allocate(10).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        .put(14.toByte()).put(rideState.toByte()).putInt(revision).putInt(echo).array()
    private fun tick() {
        if(!simulating && revision!=0 && ble.ready.get() && (sent==0L || SystemClock.elapsedRealtime()-sent>2400)){
            sent=SystemClock.elapsedRealtime()
            runCatching{ble.write(statePacket(),true)}
        }
        val sessionId=navigationId
        val loc = lastLoc
        if (simulating && route != null) {
            advanceSim()
        } else if (loc != null) {
            maybeRoute(loc)
        }
        if(simulating && simPoint==null)return
        val here = simPoint ?: loc?.let { gcj(it) } ?: return
        val now = SystemClock.elapsedRealtime()
        if (now - nightAt > 60000) {
            nightAt = now
            night = Sun.isNight(here.lat, here.lng)
            if(!simulating)UiTheme.remember(this, here.lat, here.lng)
            UiTheme.applyLater(this)
        }
        val ride = route
        val hint = if(simulating)simAlong else if (matchEpoch == routeEpoch) matchAlong else -1.0
        val progress = ride?.progress(here.lng, here.lat, hint)?.let{
            if(simulating)it.copy(along=simAlong,remain=(ride.distanceM-simAlong).coerceAtLeast(0.0)) else it
        }
        if (progress != null && progress.offRouteM < 35.0) {
            matchAlong = progress.along
            matchEpoch = routeEpoch
        } else if (progress == null || progress.offRouteM > 60.0) {
            matchAlong = -1.0
            matchEpoch = -1
        }
        if(!simulating && rideState in listOf(8,6) && !freeMode && ride===route && progress!=null && progress.remain<=12 && progress.offRouteM<=18 && loc!=null && loc.hasAccuracy() && loc.accuracy<=25 && SystemClock.elapsedRealtime()-loc.elapsedRealtimeNanos/1000000 in 0..5000)decide(3)
        riderAlong = progress?.along ?: 0.0
        if (!simulating && ride != null && progress != null && progress.offRouteM < 22 &&
            loc != null && loc.hasAccuracy() && loc.accuracy <= 30f) {
            val index = passedVia
            val end = ride.viaMeters.getOrNull(index)
            if (end != null && progress.along - end in -8.0..45.0) {
                val chain = destText
                Handler(Looper.getMainLooper()).post {
                    if (route !== ride || passedVia != index || destText != chain ||
                        !chain.contains(';') || Prefs.destChain(this) != chain) return@post
                    // Future off-route replans must not turn the rider back to a completed stop.
                    passedVia++
                    destText = chain.substringAfter(';')
                    Prefs.setTrip(this, destText, Prefs.destNames(this).substringAfter('|'), !simulating)
                    stopsListener?.invoke()
                }
            }
        }
        if (!simulating) noteAltitude(loc)
        val shown = steady(here, ride, progress)
        if (simulating || (ble.ready.get() && ble.mtu >= Proto.NAV_LEN + 3)||speech.mode==2) {
            try {
                sendNav(shown, loc, ride, progress,sessionId)
            } catch (_: Exception) {
            }
        }
        if(!simulating)maybeWeather(now, here)
        if(!simulating)maybeFeatures(now)
        if((cityAckAt==0L || now-cityAckAt>=3500) && (sdAck==0L || now-sdAck>=3500)){
            maybePrefetch(now, here)
            updateDownload(here)
        }else{NavState.dlPct=-1;NavState.dlText=""}
        maybeMap(now, here)
        if (now - uiAt > 1000) {
            uiAt = now
            NavState.tilesText = tilesLine()
            NavState.changed()
        }
    }

    /**
     * 码表上显示的位置和朝向。手机揣在兜里时 GPS 方向会跟着身体晃，所以：
     * 在路线上就把位置贴到路线上、朝向取前方一小段路线的走向，进度只进不退；
     * 不在路线上才用 GPS 方向。最后再做一次圆周平滑，慢速时保持不动。
     */
    private fun steady(here: LatLng, ride: RideRoute?, progress: Progress?): LatLng {
        var point = here
        var target = bearing
        /* 路线走向本身不抖，跟得快；只有 GPS 方向才需要重平滑 */
        var gain = 0.35
        if (ride != null && progress != null && progress.offRouteM < 25.0) {
            var along = progress.along
            if (snapEpoch == routeEpoch && snapAlong >= 0 && along < snapAlong && snapAlong - along < 20.0) {
                along = snapAlong
            }
            snapAlong = along
            snapEpoch = routeEpoch
            if (!simulating) point = ride.pose(along).first
            val a = ride.pose((along - 4.0).coerceAtLeast(0.0)).first
            val b = ride.pose((along + 14.0).coerceAtMost(ride.distanceM)).first
            val de = (b.lng - a.lng) * cos(Math.toRadians(a.lat))
            val dn = b.lat - a.lat
            if (de * de + dn * dn > 1e-12) target = (Math.toDegrees(atan2(de, dn)) + 360.0) % 360.0
            gain = if (simulating) 1.0 else 0.7
        } else {
            snapAlong = -1.0
        }
        val prev = shownBearing
        shownBearing = when {
            prev < 0 -> target
            speedKmh < 3.0 && !simulating -> prev
            else -> {
                var d = (target - prev + 540.0) % 360.0 - 180.0
                if (abs(d) < 2.0) d = 0.0
                (prev + d * gain + 360.0) % 360.0
            }
        }
        return point
    }

    /** 天气过期就后台刷新；有新数据或隔 10 分钟发一次给码表。 */
    private fun maybeWeather(now: Long, here: LatLng) {
        if (now - weatherTryAt > 30_000) {
            weatherTryAt = now
            val key = Prefs.amapKey(this)
            scope.launch(Dispatchers.IO) {
                if (Weather.refresh(here.lat, here.lng, key)) weatherSentAt = 0L
            }
        }
        val f = NavState.weather ?: return
        if (!ble.ready.get() || now - weatherSentAt < 10 * 60_000L) return
        weatherSentAt = now
        scope.launch {
            try {
                ble.write(Proto.weather(f), true)
            } catch (_: Exception) {
                weatherSentAt = 0L
            }
        }
    }

    private var demo:Simulation?=null
    private var finishAt=0L
    private fun advanceSim() {
        val ride=route?:return
        val clock=demo?.takeIf{it.route===ride}?:Simulation(ride).also{demo=it}
        clock.advance(SystemClock.elapsedRealtime(),simRate,simPaused)
        simAlong=clock.along
        val (point,heading)=ride.pose(simAlong)
        simPoint=point;speedKmh=clock.speed;bearing=heading
        val pct=(simAlong/ride.distanceM*100).toInt().coerceIn(0,100)
        if(pct!=simPosted){simPosted=pct;post("模拟骑行 $pct%% · %.2f km".format(simAlong/1000))}
        Handler(Looper.getMainLooper()).post{if(simulating)simListener?.invoke(point,clock.speed)}
        if(clock.done && finishAt==0L && simulating && demo===clock){
            finishAt=SystemClock.elapsedRealtime()
            val file=runCatching{clock.save(java.io.File(noBackupFilesDir,"simulations"))}.getOrNull()
            if(file==null){post("模拟完成，复盘保存失败");finishAt=Long.MAX_VALUE}
            else simResult=file
        }
        if(finishAt!=0L && finishAt!=Long.MAX_VALUE && SystemClock.elapsedRealtime()-finishAt>4500){
            Handler(Looper.getMainLooper()).post{if(simulating && demo===clock)stopSelf()}
        }
    }

    private fun maybeRoute(loc: Location) {
        val dest = destText
        if (dest.isEmpty() || routeJob?.isActive == true) return
        val here = gcj(loc)
        val current = route
        val off = current?.progress(here.lng, here.lat)?.offRouteM ?: Double.MAX_VALUE
        val now = SystemClock.elapsedRealtime()
        val need = when {
            current == null -> now - replanAt > 8000
            off > 45 && now - replanAt > 20000 -> true
            else -> false
        }
        if (!need) return
        if (loc.longitude !in 73.0..135.5 || loc.latitude !in 3.0..54.0) {
            replanAt = now
            post(if (loc.latitude == 0.0 && loc.longitude == 0.0) "还没有有效定位" else "定位不在国内，高德无法规划骑行")
            return
        }
        routeJob = scope.launch {
            try {
                val key = Prefs.amapKey(this@NavService)
                if (key.isBlank()) {
                    post("请先填写 Web 服务 Key")
                    return@launch
                }
                post(if (current == null) "正在向高德规划路线" else "偏离路线，正在重新规划")
                val stops = parseStops(dest)
                val built = if (stops.size >= 2) {
                    Amap.bicycleThrough(key, here, stops)
                } else {
                    val target = stops.firstOrNull() ?: parsePoint(dest) ?: Amap.geocode(key, dest)
                    Amap.bicycle(key, here, target)
                }
                val feats = RouteFeatures(built)
                withContext(Dispatchers.Main) {
                    if (destText != dest) return@withContext
                    passedVia = 0
                    features = feats
                    routeEpoch++
                    gpsGrade = 127
                    altAlong = -1.0
                    if (simulating) simAlong = 0.0
                    replanAt = SystemClock.elapsedRealtime()
                    currentRide = built
                    route = built
                    routeListener?.invoke(built)
                }
                if (route !== built) return@launch
                val km = built.distanceM / 1000.0
                post("路线 ${"%.1f".format(km)} km")
                featureAt = 0L
                val main = Handler(Looper.getMainLooper())
                try {
                    built.grade = Grade.load(built)
                    if (!isActive || route !== built) return@launch
                    if (built.grade != null) {
                        mapForce = true
                        val up = built.grade?.ascentM ?: 0
                        if (up >= 20) post("全程爬升 ${up} 米")
                        main.post { if (route === built) routeListener?.invoke(built) }
                    }
                } catch (_: Exception) {
                }
                try {
                    feats.setDrive(Amap.driveSteps(key, built))
                    driveError = ""
                } catch (e: Exception) {
                    driveError = e.message ?: "驾车路线失败"
                }
                featureAt = 0L
            } catch (e: Exception) {
                if (!isActive || dest != destText) return@launch
                replanAt = SystemClock.elapsedRealtime()
                post(e.message ?: "规划失败")
            }
        }
    }

    private fun parseStops(text: String): List<LatLng> {
        if (!text.contains(";")) return listOfNotNull(parsePoint(text))
        return text.split(";").mapNotNull { parsePoint(it) }
    }

    private fun parsePoint(text: String): LatLng? {
        val p = text.split(",")
        if (p.size != 2) return null
        val lng = p[0].trim().toDoubleOrNull() ?: return null
        val lat = p[1].trim().toDoubleOrNull() ?: return null
        if (lng !in -180.0..180.0 || lat !in -90.0..90.0) return null
        return LatLng(lng, lat)
    }

    /**
     * 一旦进入转弯前 80 米，就把这次转弯锁到弯心。
     * 弯心一过就放开，下一条马上发出去；再往后再留，距离会被压成 0。
     * 还没到弯心时，路口判断或定位向前跳一下，不能提前变成下一条直行。
     */
    private fun keepTurn(raw: Progress, guided: Progress): Progress {
        if (turnLockEpoch != routeEpoch) {
            turnLockAlong = -1.0
            turnLockManeuver = 0
            turnLockName = ""
            turnLockEpoch = routeEpoch
        }
        if (raw.maneuver in 2..6 && raw.signDist in 0.0..80.0) {
            turnLockAlong = raw.along + raw.signDist
            turnLockManeuver = raw.maneuver
            turnLockName = raw.name
        }
        if (turnLockAlong >= 0.0 && raw.along >= turnLockAlong) {
            turnLockAlong = -1.0
            turnLockManeuver = 0
            turnLockName = ""
            return guided
        }
        if (turnLockAlong >= 0.0 && guided.maneuver !in 2..6) {
            val name = if (maneuverWord(guided.name) && turnLockName.isNotBlank()) turnLockName else guided.name
            return guided.copy(
                maneuver = turnLockManeuver,
                distTurn = (turnLockAlong - raw.along).coerceAtLeast(0.0),
                name = name
            )
        }
        return guided
    }

    private fun sendNav(here: LatLng, loc: Location?, ride: RideRoute?, progress: Progress?,sessionId:Int) {
        val remain = progress?.remain ?: 0.0
        val speed = if (simulating) speedKmh else if (loc != null && loc.hasSpeed() && loc.speed > 1.2f) loc.speed * 3.6 else speedKmh
        val eta = when {
            ride == null -> 0
            speed > 1.2 -> (remain / (speed / 3.6) / 60.0).roundToInt().coerceAtLeast(1)
            ride.distanceM > 1 -> (ride.durationSec * (remain / ride.distanceM) / 60.0).roundToInt()
            else -> 0
        }
        val feats = features
        val along = progress?.along ?: 0.0
        val guided = when {
            progress == null -> null
            ride != null && destText.isEmpty() && progress.remain <= 20.0 ->
                progress.copy(maneuver=7,distTurn=progress.remain,name="到达终点")
            feats != null -> feats.guide(progress)
            else -> progress
        }
        val cue = if(simulating && demo?.done==true)progress?.copy(maneuver=7,remain=0.0,distTurn=0.0,signManeuver=0) else if (progress != null && guided != null) keepTurn(progress, guided) else guided
        val light = feats?.lightAhead(along)
        val cam = feats?.cameraAhead(along)
        val limit = feats?.limitAt(along) ?: 0
        var flags = 0
        if (night) flags = flags or Proto.FLAG_NIGHT
        if (simulating) flags = flags or Proto.FLAG_SIM
        if (ride != null) flags = flags or Proto.FLAG_ROUTE
        if (progress != null && progress.offRouteM > 45) flags = flags or Proto.FLAG_OFFROUTE
        if (ride != null && routeJob?.isActive == true) flags = flags or Proto.FLAG_REROUTE
        val cal = Calendar.getInstance()
        val hill = ride?.grade?.ahead(along)
        val nav = Proto.Nav(
            speedX10 = (speedKmh * 10).roundToInt().coerceIn(0, 3000),
            bearingX10 = ((if (shownBearing >= 0) shownBearing else bearing) * 10).roundToInt().coerceIn(0, 3599),
            distTurnM = (cue?.distTurn ?: 0.0).roundToInt().coerceAtLeast(0),
            remainM = remain.roundToInt().coerceAtLeast(0),
            etaMin = eta.coerceAtLeast(0),
            maneuver = if (ride == null) 0 else cue?.maneuver ?: 1,
            latE7 = Geo.e7(here.lat),
            lngE7 = Geo.e7(here.lng),
            name = cue?.name ?: "",
            speedLimit = limit,
            flags = flags,
            lightDist = light?.first?.roundToInt()?.coerceAtMost(65000) ?: Proto.NONE16,
            lightsLeft = light?.second ?: 0,
            camDist = cam?.roundToInt()?.coerceAtMost(65000) ?: Proto.NONE16,
            progressPm = tripProgress(ride, remain),
            clockMin = cal.get(Calendar.HOUR_OF_DAY) * 60 + cal.get(Calendar.MINUTE),
            nextManeuver = cue?.nextManeuver ?: 0,
            dlPct = dlPct,
            signManeuver = cue?.signManeuver ?: 0,
            signDist = cue?.signDist?.takeIf { it >= 0 }?.roundToInt()?.coerceIn(0, Proto.NONE16) ?: Proto.NONE16,
            gradePct = gradeNow(ride, along),
            aheadKind = hill?.let { if (it.rise >= 0) 1 else 2 } ?: 0,
            aheadDist = hill?.let { (it.start - along).roundToInt().coerceIn(0, Proto.NONE16) } ?: Proto.NONE16,
            aheadRise = hill?.let { kotlin.math.abs(it.rise).roundToInt().coerceIn(0, 255) } ?: 0
        )
        val totals = if (terrainSupported && ble.mtu >= Proto.NAV_LEN + 7) ride?.grade else null
        // Extended live telemetry. Never publish replay or a stale fix as a ride.
        val replay=simulating && (flags and Proto.FLAG_SIM)!=0 && ride!=null && simPoint!=null
        if (ble.ready.get() && ble.mtu>=Proto.NAV_LEN+3 && (replay || (!simulating && loc != null && !loc.isFromMockProvider &&
            SystemClock.elapsedRealtimeNanos() - loc.elapsedRealtimeNanos in 0L..3_000_000_000L))) {
            val nowSd=SystemClock.elapsedRealtime()
            if(sdId!=0 && progress!=null && nowSd-sdSent>=1000){
                val index=SdBook.index(progress.along)
                if(index!=sdIndex){sdIndex=index;sdAck=0}
                val message=java.nio.ByteBuffer.allocate(7).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                    .put(0x0c.toByte()).putInt(sdId).putShort(index.toShort()).array()
                runCatching{ble.write(message,false)}
                sdSent=nowSd
            }
            val base = Proto.nav(nav, totals)
            if (ble.mtu >= 107) {
                val frame = base.copyOf(104)
                if (base.size < 81) frame.fill(0xff.toByte(), 77, 81)
                val raw = if(replay)here else gcj(requireNotNull(loc))
                val data = java.nio.ByteBuffer.wrap(frame).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                data.putInt(16, Geo.e7(raw.lat))
                data.putInt(20, Geo.e7(raw.lng))
                frame[81] = 0x52
                frame[82] = 1
                if(replay){
                    frame[83]=if(simPaused)7 else 3
                    data.putFloat(84,Float.NaN);data.putFloat(88,Float.NaN);data.putFloat(100,Float.NaN)
                }else{
                requireNotNull(loc)
                frame[83] = ((if (measuredSpeed) 1 else 0) or
                    (if (loc.hasBearing() && (!loc.hasBearingAccuracy() || loc.bearingAccuracyDegrees <= 35f)) 2 else 0)).toByte()
                if (loc.hasBearing()) data.putShort(3,(loc.bearing * 10).roundToInt().coerceIn(0,3599).toShort())
                data.putFloat(84,if (loc.hasAltitude()) loc.altitude.toFloat() else Float.NaN)
                data.putFloat(88,if (loc.hasAccuracy()) loc.accuracy else Float.NaN)
                data.putInt(92,(System.currentTimeMillis()/1000L).toInt())
                data.putInt(96,(loc.elapsedRealtimeNanos/1000000L).toInt())
                data.putFloat(100,if (loc.hasVerticalAccuracy()) loc.verticalAccuracyMeters else Float.NaN)
                }
                // BLE preview of the actual planned polyline, independent of road tiles.
                // Reserve four bytes for the route session, even when the preview fills the MTU.
                val tagged=!replay && ride!=null && sessionId!=0 && ble.mtu>=111
                val extra=if(tagged)4 else 0
                fun writeFix(packet:ByteArray){
                    if(sessionId!=navigationId)return
                    if(!tagged){ble.write(packet,false);return}
                    val msg=packet.copyOf(packet.size+4)
                    msg[83]=(msg[83].toInt() or 128).toByte()
                    java.nio.ByteBuffer.wrap(msg).order(java.nio.ByteOrder.LITTLE_ENDIAN).putInt(packet.size,sessionId)
                    ble.write(msg,false)
                }
                val capacity = ((minOf(ble.mtu-3,241)-105-extra)/4).coerceIn(0,34)
                if(ride!=null && progress!=null && capacity>=2 && remain>0.0){
                    val offsets=previewOffsets(ride.cum,along,ride.distanceM,capacity)
                    val count=offsets.size
                    val preview = frame.copyOf(105+count*4)
                    preview[104]=count.toByte()
                    val dst=java.nio.ByteBuffer.wrap(preview).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                    val east=111320.0*kotlin.math.cos(Math.toRadians(raw.lat))
                    for(i in 0 until count){
                        val pt=ride.pose(offsets[i]).first
                        dst.putShort(105+i*4,((pt.lng-raw.lng)*east).roundToInt().coerceIn(-32767,32767).toShort())
                        dst.putShort(107+i*4,((pt.lat-raw.lat)*110540.0).roundToInt().coerceIn(-32767,32767).toShort())
                    }
                    writeFix(preview)
                }else writeFix(frame)
            } else if (replay || measuredSpeed) ble.write(base,false)
        }
        if(!simulating || !simPaused)maybeSpeak(nav, ride)
        NavState.speed = speedKmh
        NavState.hasRoute = ride != null
        NavState.maneuver = nav.maneuver
        NavState.distTurn = nav.distTurnM
        NavState.road = nav.name
        NavState.remain = nav.remainM
        NavState.etaMin = nav.etaMin
        NavState.lightDist = if (light != null) nav.lightDist else -1
        NavState.lightsLeft = nav.lightsLeft
        NavState.limit = limit
        NavState.camDist = if (cam != null) nav.camDist else -1
        NavState.gradePct = nav.gradePct
        NavState.aheadKind = nav.aheadKind
        NavState.aheadDist = if (hill != null) nav.aheadDist else -1
    }

    /**
     * 路口提前说一声。合成要几百毫秒，所以档位留得比较宽。
     * 音量关掉时只记住已经过了哪一档，避免再打开时把旧提示补播出来。
     */
    private fun maybeSpeak(nav: Proto.Nav, ride: RideRoute?) {
        if (ride == null) {
            if (speakEpoch != -1) {
                speakEpoch = -1
                spokeArrive = false
                spokenTurnAt = -1
                spokenBand = -1
                offAnnounced = false
                speech.halt()
            }
            return
        }
        val muted = speech.mode != 2 || voicePaused
        if (muted) speech.halt()
        if (speakEpoch != routeEpoch) {
            val resumed = speakEpoch >= 0
            speakEpoch = routeEpoch
            spokeArrive = false
            spokenTurnAt = -1
            spokenBand = -1
            spokenCamAt = -1
            spokenStraightAt = -1
            straightSaidAlong = -1.0
            spokenGradeAt = -1
            spokenGradeBand = -1
            spokeAscent = false
            offAnnounced = false
            if (!muted) sayAloud(if (resumed) "路线已更新，${tripPhrase(ride.distanceM)}" else "开始导航，${tripPhrase(ride.distanceM)}")
            return
        }
        if (muted) {
            rememberTurn(nav)
            offerGrade(ride, false)
            offerAscent(ride, false)
            offerStraight(nav, false)
            return
        }
        if ((nav.flags and Proto.FLAG_OFFROUTE) != 0) {
            val now = SystemClock.elapsedRealtime()
            if (!offAnnounced && (spokeOffAt==0L || now - spokeOffAt > 20_000)) {
                offAnnounced = true
                spokeOffAt = now
                sayAloud("您已偏离路线")
            }
            return
        }
        offAnnounced = false
        if (!spokeArrive && nav.remainM in 0..5) {
            spokeArrive = true
            sayAloud("到达目的地")
            return
        }
        val cue = turnCue(nav)
        if (cue != null && offerTurn(cue.first, cue.second, nav.name)) return
        if(speech.level<3)return
        if (offerGrade(ride, true)) return
        if (offerAscent(ride, true)) return
        if (offerStraight(nav, true)) return
        if (nav.camDist != Proto.NONE16 && nav.camDist in 40..250) {
            val at = (riderAlong + nav.camDist).roundToInt()
            if (spokenCamAt < 0 || abs(at - spokenCamAt) > 60) {
                spokenCamAt = at
                sayAloud("前方有电子眼")
            }
        }
    }

    private fun sayAloud(text: String) {
        val problem = speech.problem
        if (problem != null) {
            if (!speakProblemPosted) {
                speakProblemPosted = true
                post(problem)
            }
            return
        }
        speech.say(text)
    }

    private fun gradeNow(ride: RideRoute?, along: Double): Int {
        val dem = ride?.grade?.pctAt(along)
        if (dem != null) return dem
        return if (ride == null) 127 else gpsGrade
    }

    /** 高程服务还没回来时，用手机海拔估当前坡度。间隔太短或跳变太大就丢掉。 */
    private fun noteAltitude(loc: Location?) {
        if (loc == null || !loc.hasAltitude()) return
        val along = riderAlong
        if (altAlong < 0 || along + 5 < altAlong) {
            altAlong = along
            altM = loc.altitude
            return
        }
        val dist = along - altAlong
        if (dist < 30) return
        if (dist > 90) {
            altAlong = along
            altM = loc.altitude
            return
        }
        val g = (loc.altitude - altM) / dist
        if (abs(g) <= 0.22) gpsGrade = (g * 100).roundToInt().coerceIn(-40, 40)
        altAlong = along
        altM = loc.altitude
    }

    private fun offerGrade(ride: RideRoute, speak: Boolean): Boolean {
        val hill = ride.grade?.ahead(riderAlong) ?: return false
        val dist = (hill.start - riderAlong).roundToInt()
        val band = when (dist) {
            in 220..560 -> 400
            in 40..160 -> 80
            else -> 0
        }
        if (band == 0) return false
        val at = hill.start.roundToInt()
        if (spokenGradeAt < 0 || abs(at - spokenGradeAt) > 40) {
            spokenGradeAt = at
            spokenGradeBand = -1
        }
        if (spokenGradeBand >= 0 && band >= spokenGradeBand) return false
        if (!speak || speech.busy) {
            if (!speak) spokenGradeBand = band
            return false
        }
        spokenGradeBand = band
        val rise = kotlin.math.abs(hill.rise).roundToInt().coerceAtLeast(1)
        val up = hill.rise >= 0
        val text = when {
            band == 400 && up -> "前方上坡，爬升${zhMeters(rise)}"
            band == 400 -> "前方下坡，下降${zhMeters(rise)}，注意减速"
            up -> "即将上坡"
            else -> "即将下坡，注意减速"
        }
        sayAloud(text)
        return true
    }

    private fun offerAscent(ride: RideRoute, speak: Boolean): Boolean {
        val g = ride.grade ?: return false
        if (spokeAscent) return false
        spokeAscent = true
        if (!speak || g.ascentM < 20) return false
        if (speech.busy) {
            spokeAscent = false
            return false
        }
        sayAloud("全程爬升${zhMeters(g.ascentM)}")
        return true
    }

    private fun offerStraight(nav: Proto.Nav, speak: Boolean): Boolean {
        val until = when {
            nav.signManeuver in 2..6 && nav.signDist != Proto.NONE16 -> nav.signDist
            nav.maneuver in 2..6 -> nav.distTurnM
            else -> nav.remainM
        }
        if (until < 600) return false
        val soon = turnCue(nav)?.second
        if (soon != null && soon <= 700) return false
        val key = (riderAlong + until).roundToInt()
        val fresh = spokenStraightAt < 0 || abs(key - spokenStraightAt) > 80
        val again = !fresh && riderAlong - straightSaidAlong > 1500 && until > 800
        if (!fresh && !again) return false
        if (!speak || speech.busy) {
            if (!speak) {
                spokenStraightAt = key
                straightSaidAlong = riderAlong
            }
            return false
        }
        spokenStraightAt = key
        straightSaidAlong = riderAlong
        val road = nav.name.trim().replace("\u0000", "")
        val where = if (road.isEmpty() || road == "终点" || road == "直行" || road.contains("转") || road.contains("掉头")) {
            "当前道路"
        } else {
            road.take(12)
        }
        sayAloud("沿${where}继续行驶${zhMeters(until)}")
        return true
    }

    private fun zhMeters(meters: Int): String {
        val m = meters.coerceAtLeast(0)
        if (m >= 1000) {
            val tenths = ((m + 50) / 100).coerceAtLeast(10)
            val whole = tenths / 10
            val frac = tenths % 10
            val head = if (whole == 2) "两" else zhInt(whole)
            return if (frac == 0) "${head}公里" else "${head}点${zhDigit(frac)}公里"
        }
        val rounded = when {
            m >= 200 -> (m + 25) / 50 * 50
            m >= 40 -> (m + 5) / 10 * 10
            else -> m
        }
        return "${zhInt(rounded)}米"
    }

    private fun zhDigit(n: Int) = "零一二三四五六七八九"[n.coerceIn(0, 9)].toString()

    private fun zhInt(n: Int): String {
        if (n <= 0) return "零"
        if (n < 10) return zhDigit(n)
        if (n < 20) return if (n == 10) "十" else "十${zhDigit(n - 10)}"
        if (n < 100) {
            val o = n % 10
            return zhDigit(n / 10) + "十" + if (o == 0) "" else zhDigit(o)
        }
        if (n < 1000) {
            val rest = n % 100
            val head = if (n / 100 == 2) "两" else zhDigit(n / 100)
            val mid = when {
                rest == 0 -> ""
                rest < 10 -> "零${zhDigit(rest)}"
                else -> zhInt(rest)
            }
            return head + "百" + mid
        }
        val rest = n % 1000
        val head = if (n / 1000 == 2) "两" else zhDigit(n / 1000)
        val mid = when {
            rest == 0 -> ""
            rest < 100 -> "零${zhInt(rest)}"
            else -> zhInt(rest)
        }
        return head + "千" + mid
    }

    private fun rememberTurn(nav: Proto.Nav) {
        val cue = turnCue(nav) ?: return
        val at = (riderAlong + cue.second).roundToInt()
        if (spokenTurnAt < 0 || abs(at - spokenTurnAt) > 35) {
            spokenTurnAt = at
            spokenBand = -1
        }
        val band = turnBand(cue.second)
        if (band != 0 && (spokenBand < 0 || band < spokenBand)) spokenBand = band
    }

    private fun offerTurn(maneuver: Int, dist: Int, road: String): Boolean {
        val at = (riderAlong + dist).roundToInt()
        if (spokenTurnAt < 0 || abs(at - spokenTurnAt) > 35) {
            spokenTurnAt = at
            spokenBand = -1
        }
        val band = turnBand(dist)
        if (band == 0 || (spokenBand >= 0 && band >= spokenBand)) return false
        spokenBand = band
        val act = when (maneuver) {
            2 -> "左转"
            3 -> "右转"
            4 -> "稍向左转"
            5 -> "稍向右转"
            6 -> "掉头"
            else -> "转弯"
        }
        val text = when (band) {
            50 -> "前方五十米$act"
            200 -> "两百米后$act${roadTail(road)}"
            else -> "请$act"
        }
        sayAloud(text)
        return true
    }

    private fun roadTail(road: String): String {
        val n = road.trim().replace("\u0000", "").take(12)
        if (n.isEmpty() || n == "终点") return ""
        return "，进入$n"
    }

    /** 牌子上的转弯优先；没有牌子时用当前机动。 */
    private fun turnCue(nav: Proto.Nav): Pair<Int, Int>? {
        if (nav.signManeuver in 2..6 && nav.signDist != Proto.NONE16) return nav.signManeuver to nav.signDist
        if (nav.maneuver in 2..6) return nav.maneuver to nav.distTurnM
        return null
    }

    private fun turnBand(dist: Int) = when (dist) {
        in 0..12 -> 10
        in 13..50 -> 50
        in 51..200 -> if(speech.level>=2)200 else 0
        else -> 0
    }

    private fun tripPhrase(meters: Double): String {
        val m = meters.roundToInt().coerceAtLeast(0)
        if (m < 1000) return "全程${m}米"
        val tenths = (m + 50) / 100
        val whole = tenths / 10
        val frac = tenths % 10
        return if (frac == 0 || whole >= 10) "全程${whole}公里" else "全程${whole}点${frac}公里"
    }

    /**
     * 全程进度按整趟行程算：重新规划后不归零，也不回退小抖动。
     */
    private fun tripProgress(ride: RideRoute?, remain: Double): Int {
        if (ride == null || ride.distanceM <= 1) return Proto.NONE16
        if (tripTotal <= 0.0) tripTotal = ride.distanceM
        if (remain > tripTotal) tripTotal = remain
        var pm = ((tripTotal - remain) / tripTotal * 1000).roundToInt().coerceIn(0, 1000)
        if (pm < lastPm && lastPm - pm < 40) pm = lastPm
        lastPm = pm
        return pm
    }

    private fun maybeFeatures(now: Long) {
        val feats = features ?: return
        if (featureJob?.isActive == true) return
        val ver = OsmStore.version.get()
        if (feats.builtVersion == ver) return
        if (now - featureAt < 3000) return
        featureAt = now
        featureJob = scope.launch {
            try {
                feats.rebuild(ver)
            } catch (_: Exception) {
            }
        }
    }

    /**
     * 沿路线往前 6 公里的瓦片（含高德点）提前下载；新路线立刻触发。
     * 整条路线的路网在新路线时排进最低一层，趁信号好先下完，长途骑到半路没网也不会空。
     */
    private fun maybePrefetch(now: Long, here: LatLng) {
        val ride = route
        val amapKey = if (Prefs.amapPoi(this)) Prefs.amapKey(this) else ""
        if (ride == null) {
            if (now - prefetchAt > 20000) {
                prefetchAt = now
                OsmStore.ensure(OsmStore.keysFor(here, 1800.0), amapKey, OsmStore.TIER_AHEAD)
            }
            return
        }
        val fresh = prefetchEpoch != routeEpoch
        if (!fresh && now - prefetchAt < 8000) return
        prefetchEpoch = routeEpoch
        prefetchAt = now
        val keys = LinkedHashSet<Long>()
        keys.addAll(OsmStore.keysFor(here, 1800.0))
        val reach = (6000.0 + speedKmh / 3.6 * 60.0).coerceAtMost(15000.0)
        val end = minOf(ride.distanceM, riderAlong + reach)
        var d = riderAlong
        while (d <= end) {
            keys.addAll(OsmStore.keysFor(ride.pose(d).first, 500.0))
            d += 400.0
        }
        if (ride.distanceM - riderAlong < reach + 2000.0) keys.addAll(OsmStore.keysFor(ride.points.last(), 900.0))
        OsmStore.ensure(keys.toList(), amapKey, OsmStore.TIER_AHEAD)
        if (MapDownload.current==null && (fresh || now - routeFetchAt > 120_000L)) {
            routeFetchAt = now
            val all = LinkedHashSet<Long>()
            var s = riderAlong
            while (s <= ride.distanceM) {
                all.addAll(OsmStore.keysFor(ride.pose(s).first, 1200.0))
                s += 800.0
            }
            all.addAll(OsmStore.keysFor(ride.points.last(), 1800.0))
            OsmStore.ensure(all.take(60), "", OsmStore.TIER_ROUTE)
        }
    }

    private fun frameCenter(here: LatLng): LatLng {
        val ride = route
        if (ride != null) return ride.pose((riderAlong + 250.0).coerceAtMost(ride.distanceM)).first
        if (speedKmh < 6) return here
        val rad = Math.toRadians(bearing)
        val dn = cos(rad) * 200.0
        val de = sin(rad) * 200.0
        return LatLng(
            here.lng + de / (111320.0 * cos(Math.toRadians(here.lat))),
            here.lat + dn / 110540.0
        )
    }

    /** 当前地图范围里的瓦片下载进度，手机界面和码表都显示。 */
    private fun updateDownload(here: LatLng) {
        val center = frameCenter(here)
        val keys = OsmStore.keysFor(center, MapVec.Options(emptySet(), false).halfM + 80)
        val amapKey = if (Prefs.amapPoi(this)) Prefs.amapKey(this) else ""
        OsmStore.ensure(keys, amapKey)
        var have = 0
        var need = 0
        var busy = false
        for (k in keys) {
            need++
            if (OsmStore.has(k)) have++
            if (amapKey.isNotBlank()) {
                need++
                if (OsmStore.amap(k) != null) have++
            }
            if (OsmStore.loading(k)) busy = true
        }
        if (have >= need || !busy) {
            dlPct = 0xFF
            NavState.dlPct = -1
            NavState.dlText = if (have < need) "部分地图下载失败，稍后重试" else ""
        } else {
            val pct = have * 100 / need.coerceAtLeast(1)
            dlPct = pct
            NavState.dlPct = pct
            NavState.dlText = "下载周边地图 $have/$need"
        }
    }

    private fun readyCount(keys: List<Long>): Int {
        var n = 0
        for (k in keys) {
            if (OsmStore.has(k)) n += 2
            if (OsmStore.amap(k) != null) n++
        }
        return n
    }

    private fun maybeMap(now: Long, here: LatLng) {
        if(cityAckAt!=0L){
            if(now-cityAckAt<3500)return
            cityAckAt=0;mapForce=true
        }
        if(sdId!=0 && sdAck!=0L){
            if(now-sdAck<3500)return
            sdAck=0;mapForce=true
        }
        if (!ble.ready.get() || mapJob?.isActive == true) return

        if (now < mapRetryAt) return
        val center = frameCenter(here)
        if (terrainSupported && terrainJob?.isActive != true && now >= terrainRetryAt &&
            (terrain?.distance(center) ?: Double.MAX_VALUE) > 500.0) {
            terrainJob = scope.launch(Dispatchers.IO) {
                try {
                    val grid = Terrain.load(cacheDir, center)
                    if (isActive) {
                        terrain = grid
                        mapForce = true
                    }
                } catch (e: Exception) {
                    terrainRetryAt = SystemClock.elapsedRealtime() + 60_000
                    android.util.Log.w("BikeHud", "Terrain unavailable", e)
                }
            }
        }
        val opts = MapVec.Options(Prefs.poiMask(this), Prefs.buildings(this))
        val keys = OsmStore.keysFor(center, opts.halfM + 80)
        val amapKey = if (Prefs.amapPoi(this)) Prefs.amapKey(this) else ""
        OsmStore.ensure(keys, amapKey)
        val epochChanged = routeEpoch != mapEpoch
        val last = mapCenter
        val moved = if (last == null) Double.MAX_VALUE else Geo.haversine(center.lng, center.lat, last.lng, last.lat)
        val ready = readyCount(keys)
        val dirty = ready > mapReady && (dlPct == 0xFF || now - mapAt > 4000)
        val due = mapForce || epochChanged || moved > 450.0 || dirty || now - mapAt > 300_000L
        if (!due) return
        mapForce = false
        val epoch = routeEpoch
        val ride = route
        val feats = features
        val along = riderAlong
        val id = (++frameId) and 0xffff
        mapJob = scope.launch {
            try {
                val t0 = SystemClock.elapsedRealtime()
                val grid = terrain?.takeIf { terrainSupported && it.distance(center) <= 750.0 }
                val packet = MapVec.build(center, here, ride, feats, along, opts, grid)
                if (packet.raw.isEmpty()) {
                    mapEpoch = epoch
                    mapCenter = center
                    mapAt = SystemClock.elapsedRealtime()
                    mapReady = ready
                    post("等待路网下载…")
                    return@launch
                }
                val frame = Proto.frame(id, Geo.e7(center.lat), Geo.e7(center.lng), packet.raw)
                val t1 = SystemClock.elapsedRealtime()
                NavState.mapPct = 0
                NavState.changed()
                var status = ble.sendFrame(frame) { pct ->
                    NavState.mapPct = pct
                    NavState.changed()
                }
                if (status == 1 || status == 5) {
                    ble.safeMode = true
                    status = ble.sendFrame(frame) { pct ->
                        NavState.mapPct = pct
                        NavState.changed()
                    }
                }
                val t2 = SystemClock.elapsedRealtime()
                NavState.mapPct = -1
                if (status == 0) {
                    mapEpoch = epoch
                    mapCenter = center
                    mapAt = SystemClock.elapsedRealtime()
                    mapReady = ready
                    mapFails = 0
                    val kb = frame.z.size / 1024.0
                    val secs = (t2 - t1) / 1000.0
                    NavState.mapText = "地图 %.1fKB · 传输 %.1fs · 道路 %d · 兴趣点 %d · 瓦片 %d/%d".format(
                        kb, secs, packet.shapes, packet.pois, packet.tilesReady, packet.tilesTotal
                    )
                    post(if (packet.tilesReady == 0) "已发送路线，周边地图下载中" else "地图已更新（%.1fKB，%.1f 秒）".format(kb, (t2 - t0) / 1000.0))
                } else {
                    mapFails++
                    mapRetryAt = SystemClock.elapsedRealtime() + if (status == 6) 1500L else 4000L
                    mapForce = true
                    post("地图发送失败（${frameError(status)}），稍后重试")
                }
            } catch (e: Exception) {
                NavState.mapPct = -1
                mapRetryAt = SystemClock.elapsedRealtime() + 5000L
                mapForce = true
                post(e.message ?: "地图发送失败")
            }
            NavState.changed()
        }
    }

    private fun frameError(status: Int) = when (status) {
        -1 -> "码表没回应"
        1 -> "校验错误"
        2 -> "解压失败"
        3 -> "格式错误"
        4 -> "太大"
        5 -> "丢包"
        6 -> "码表忙"
        else -> "错误 $status"
    }

    private fun tilesLine(): String {
        val err = OsmStore.lastError
        val lines = arrayListOf(NavState.dlText)
        if (err.isNotBlank()) lines.add("路网：$err（自动重试）")
        val queued = OsmStore.pending()
        if (queued > 0) lines.add("后台缓存路线地图，剩 $queued 块")
        features?.let { f ->
            val total = f.drive.sumOf { it.lights }
            lines.add(if (driveError.isNotBlank()) "红绿灯：$driveError" else "路线红绿灯 ${f.lights.size}（高德计 $total）")
        }
        if (Prefs.amapPoi(this) && Prefs.amapKey(this).isNotBlank()) {
            val a = OsmStore.amapStats()
            lines.add(if (a[0] == 0) "高德兴趣点：未取到" else "高德兴趣点 ${a[3]}")
            if (OsmStore.amapError.isNotBlank()) lines.add("高德错误：${OsmStore.amapError}")
        }
        return lines.filter { it.isNotBlank() }.joinToString("\n")
    }

    private var bleLine = "蓝牙未连接"
    private var navLine = ""

    private fun postBle(text: String) {
        bleLine = text
        NavState.bleText = text
        if(NavState.connected && !ble.ready.get() && ::speech.isInitialized && speech.level==3)speech.say("手机连接已断开")
        NavState.connected = ble.ready.get()
        if (!NavState.connected) NavState.battery = -1
        show()
    }

    private fun post(text: String) {
        navLine = text
        NavState.navText = text
        show()
    }

    private fun show() {
        val text = listOf(bleLine, navLine).filter { it.isNotBlank() }.joinToString("\n")
        statusText = text
        NavState.changed()
        val nm = getSystemService(NotificationManager::class.java)
        nm.notify(1, notification(text.replace('\n', ' ')))
    }

    private fun startInForeground(text: String) {
        if (Build.VERSION.SDK_INT >= 26) {
            val channel = NotificationChannel("bikehud", "骑行导航", NotificationManager.IMPORTANCE_LOW)
            getSystemService(NotificationManager::class.java).createNotificationChannel(channel)
        }
        val notification = notification(text)
        val type = if (Build.VERSION.SDK_INT >= 34) {
            ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION or ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        } else {
            ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION
        }
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(1, notification, type)
        } else {
            startForeground(1, notification)
        }
    }

    private fun notification(text: String) = NotificationCompat.Builder(this, "bikehud")
        .setContentTitle("骑迹蓝图")
        .setContentText(text)
        .setSmallIcon(android.R.drawable.ic_menu_mylocation)
        .setOngoing(true)
        .build()

    companion object {
        const val ACTION_CONNECT = "connect"
        const val ACTION_NAV = "nav"
        const val ACTION_SIM = "sim"
        const val ACTION_STOP = "stop"
        const val ACTION_SET = "set"
        const val ACTION_REFRESH = "refresh"
        const val EXTRA_DEST = "dest"
        const val EXTRA_NAME = "name"
        const val EXTRA_KEY = "key"
        const val EXTRA_VALUE = "value"
        var stopsListener: (() -> Unit)? = null
        var routeListener: ((RideRoute) -> Unit)? = null
        var simListener: ((LatLng, Double) -> Unit)? = null
        @Volatile var simulating = false
        @Volatile var simRate = 5.0
        @Volatile var simPaused=false
        @Volatile var simResult:java.io.File?=null
        @Volatile var rideState=0
        @Volatile var completed:java.io.File?=null
        @Volatile var freeMode=false
        @Volatile var startedAt=0L
        @Volatile var running = false
        @Volatile var statusText = "未启动"
        @Volatile internal var pendingBook:RideRoute?=null
        @Volatile var currentRide: RideRoute? = null
    }
}
