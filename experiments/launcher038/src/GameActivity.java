package com.sop.recomp;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import java.io.File;
import java.io.FileOutputStream;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

public final class GameActivity extends Activity implements SurfaceHolder.Callback, android.hardware.input.InputManager.InputDeviceListener {
    private android.hardware.input.InputManager manager;
    private boolean attached, manualHidden, leaving, displayFps;
    private final FrameMode frameMode=new FrameMode();
    private FrameLayer layer;
    private long nextThermal;
    private native int nativeRate(int mode,boolean warm);
    private void updateRate(){
        long now=android.os.SystemClock.elapsedRealtime();
        if(android.os.Build.VERSION.SDK_INT>=29 && now>=nextThermal){
            android.os.PowerManager pm=getSystemService(android.os.PowerManager.class);
            if(pm!=null)frameMode.updateThermal(pm.getCurrentThermalStatus(),now);
            nextThermal=now+2000;
        }
        if(started)frameMode.live=nativeRate(frameMode.mode,frameMode.warm);
    }
    private void changeRate(){
        String[] choices={"20 FPS sustentados","25 FPS automáticos","30 FPS","Livre, inclusive em cenas em tempo real"};
        int selected=frameMode.mode==20?0:frameMode.mode==25?1:frameMode.mode==30?2:3;
        new android.app.AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert)
            .setTitle("Limite nesta partida").setSingleChoiceItems(choices,selected,(d,n)->{
                frameMode.select(FrameMode.VALUES[n]);updateRate();d.dismiss();
                resToast="Limite alterado"+frameMode.caption();resToastUntil=System.currentTimeMillis()+1800;
            }).setNegativeButton("Cancelar",null).show();
    }
    private SharedPreferences preferences;
    private void updatePadDevices(){
        attached=MainActivity.padPresent() && preferences.getBoolean("hide",true);
        showTouch=!attached && !manualHidden;
        resetInput();
    }
    private void resetInput(){
        hwButtons.clear(); hwLx=hwLy=hwRx=hwRy=128;hwL2=hwR2=0;
        if(overlayView!=null)overlayView.clearTouch();
        pushPadState();
    }
    public void onInputDeviceAdded(int id){updatePadDevices();}
    public void onInputDeviceRemoved(int id){updatePadDevices();}
    public void onInputDeviceChanged(int id){updatePadDevices();}
    protected void onStart(){super.onStart();manager.registerInputDeviceListener(this,handler);updatePadDevices();}
    protected void onStop(){manager.unregisterInputDeviceListener(this);resetInput();super.onStop();}
    private void leave(int resolution){
        if(leaving)return;
        leaving=true;
        handler.removeCallbacks(ticker);
        resetInput();
        if(started){nativeStopGame();started=false;}
        if(resolution>=0){
            preferences.edit().putInt("res_idx",resolution).apply();
            setResult(MainActivity.RESTART);
        }
        finish();
    }
    private void confirmLeave(int idx){
        new android.app.AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert)
            .setTitle(idx<0?"Voltar ao launcher?":"Reiniciar em "+RES_LABELS[idx]+"?")
            .setMessage("O progresso desde o último salvamento será perdido. Espere o ícone de salvamento desaparecer antes de continuar.")
            .setNegativeButton("Cancelar",null).setPositiveButton(idx<0?"Sair":"Reiniciar",(d,n)->leave(idx)).show();
    }
    private void resolution(){
        new android.app.AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert)
            .setTitle("Resolução do jogo").setSingleChoiceItems(RES_LABELS,resIdx,(d,n)->{
                d.dismiss();if(n!=resIdx)confirmLeave(n);
            }).setNegativeButton("Cancelar",null).show();
    }
    @Override public void onBackPressed(){
        if(!started){leave(-1);return;}
        resetInput();
        new android.app.AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert)
            .setTitle("Partida em andamento").setItems(new String[]{"Continuar","Resolução atual · "+RES_LABELS[resIdx],
                displayFps?"Ocultar FPS":"Mostrar FPS","Limite de FPS","Voltar ao launcher"},(d,n)->{
                    if(n==1)resolution();
                    if(n==2){displayFps=!displayFps;preferences.edit().putBoolean("fps",displayFps).apply();overlayView.invalidate();}
                    if(n==3)changeRate();
                    if(n==4)confirmLeave(-1);
            }).show();
    }
    static {
        System.loadLibrary("player");
    }

    private native void nativeSetSurface(Surface surface, int w, int h);
    private native boolean nativeStartGame(String nativeDir, String filesDir, String extDir, boolean pt, boolean mix, boolean fx, boolean burst, boolean quiet, boolean shadows, int quality43, int target, boolean warm, Object layer);
    private native void nativeUpdatePad(String state);
    private native void nativeSetFlipY(boolean flip);
    // Only emit counters, never game state. Sample outside the rendering thread.
    private long sampleAtMs, sampleFrames;
    private void samplePerformance(long frames) {
        long now=android.os.SystemClock.elapsedRealtime();
        if(sampleAtMs==0 || frames<sampleFrames) {
            sampleAtMs=now;
            sampleFrames=frames;
            return;
        }
        long dt=now-sampleAtMs;
        if(dt<5000)return;
        int thermal=-1;
        if(android.os.Build.VERSION.SDK_INT>=29) {
            android.os.PowerManager pm=getSystemService(android.os.PowerManager.class);
            if(pm!=null)thermal=pm.getCurrentThermalStatus();
        }
        android.util.Log.i("SopPerf",String.format(java.util.Locale.ROOT,
                "frames=%d duration_ms=%d fps=%.2f thermal=%d res=%s limit=%d",
                frames-sampleFrames,dt,1000.0*(frames-sampleFrames)/dt,thermal,RES_LABELS[resIdx],frameMode.live));
        sampleAtMs=now;
        sampleFrames=frames;
    }
    private native float nativeGetFps();
    private native long nativeGetFrames();
    private native void nativeStopGame();
    private native boolean nativeGameExited();
    private boolean restartPending;

    private SurfaceView surfaceView;
    private OverlayView overlayView;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private boolean started = false;
    private boolean showTouch = true;
    private static final int[][] RES_MODES = {{1280, 720}, {960, 540}, {854, 480}, {640, 360}};
    private static final String[] RES_LABELS = {"720p", "540p", "480p", "360p"};
    private int resIdx = 0;
    private String resToast = "";
    private long resToastUntil = 0;
    private String statusText = "Verificando arquivos...";

    // Hardware gamepad state
    private final Set<String> hwButtons = new HashSet<>();
    private int hwLx = 128, hwLy = 128, hwRx = 128, hwRy = 128, hwL2 = 0, hwR2 = 0;

    // Touch gamepad state
    private final Set<String> touchButtons = new HashSet<>();
    private int touchLx = 128, touchLy = 128, touchRx = 128, touchRy = 128;

    private String lastPadSent = "";

    private final Runnable ticker = new Runnable() {
        @Override
        public void run() {
            if (started && nativeGameExited()) {
                nativeStopGame();
                started = false;
                restartPending = true;
                statusText = "Jogo interrompido. Toque para reiniciar.";
            } else if (!started && !restartPending) {
                tryStart();
            } else if (started) {
                float fps = nativeGetFps();
                long frames = nativeGetFrames();
                updateRate();
                samplePerformance(frames);
                if (System.currentTimeMillis() < resToastUntil && !resToast.isEmpty()) {
                    statusText = resToast;
                } else {
                    statusText = String.format(java.util.Locale.getDefault(),"%.1f FPS   ·   %s%s", fps, RES_LABELS[resIdx], frameMode.caption());
                }
            }
            if(overlayView!=null && (displayFps || !started))overlayView.invalidate();
            handler.postDelayed(this, started ? 250 : 1500);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        hideSystemUi();

        FrameLayout root = new FrameLayout(this);
        // Keep the game buffer at source resolution. Let Android scale the
        // layer, leaving the separate touch overlay at display resolution.
        root.setBackgroundColor(0xff000000);
        surfaceView = new SurfaceView(this) {
            @Override protected void onMeasure(int widthSpec, int heightSpec) {
                int w = MeasureSpec.getSize(widthSpec);
                int h = MeasureSpec.getSize(heightSpec);
                setMeasuredDimension(Math.min(w, h * 16 / 9), Math.min(h, w * 9 / 16));
            }
        };
        SharedPreferences prefs = preferences = getSharedPreferences("sop_cfg", MODE_PRIVATE);
        manager=(android.hardware.input.InputManager)getSystemService(INPUT_SERVICE);
        displayFps=prefs.getBoolean("fps",true);
        frameMode.select(MainActivity.frameMode(prefs));
        updateRate();
        resIdx = Math.max(0, Math.min(RES_MODES.length - 1, prefs.getInt("res_idx", 0)));
        if(android.os.Build.VERSION.SDK_INT>=33 && resIdx==0 && prefs.getBoolean("direct36",false))
            layer=new FrameLayer();
        writeResCfg();

        surfaceView.getHolder().setFixedSize(RES_MODES[resIdx][0], RES_MODES[resIdx][1]);
        surfaceView.getHolder().addCallback(this);
        root.addView(surfaceView, new FrameLayout.LayoutParams(-1, -1, android.view.Gravity.CENTER));

        overlayView = new OverlayView(this);
        root.addView(overlayView);
        setContentView(root);

        tryStart();
        handler.postDelayed(ticker, 500);
    }

    private void writeResCfg() {
        try (FileOutputStream fos = new FileOutputStream(new File(getFilesDir(), "res.cfg"))) {
            String s = RES_MODES[resIdx][0] + " " + RES_MODES[resIdx][1] + "\n";
            fos.write(s.getBytes());
        } catch (Exception ignored) {}
    }

    private void hideSystemUi() {
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE
            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_FULLSCREEN
            | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
        );
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemUi();
    }

    private void tryStart() {
        if (started || leaving) return;
        File filesDir = getFilesDir();
        File extDir = getExternalFilesDir(null);
        File aot = new File(filesDir, "libbbaot.so");
        File boot = new File(filesDir, "boot-linked.bin");
        File content = new File(filesDir, "content.bin");
        File setpc = new File(filesDir, "setpc-inline.bin");
        File app0 = extDir != null ? new File(extDir, "app0") : null;

        if (!aot.exists() || !boot.exists() || !content.exists() || !setpc.exists()
            || app0 == null || !app0.isDirectory()) {
            statusText = "Faltam arquivos:\n"
                + "libbbaot.so=" + aot.exists() + " boot=" + boot.exists()
                + "\nsetpc=" + setpc.exists() + " app0=" + (app0 != null && app0.isDirectory());
            return;
        }
        String nativeDir = getApplicationInfo().nativeLibraryDir;
        statusText = "Iniciando Stranger of Paradise...";
        started = nativeStartGame(nativeDir, filesDir.getAbsolutePath(), extDir.getAbsolutePath(), preferences.getBoolean("pt",true),preferences.getBoolean("mix",true),preferences.getBoolean("fx",true),preferences.getBoolean("burst_rebuild",false),preferences.getBoolean("short",true),preferences.getBoolean("shadows",true),preferences.getInt("castle43",0),frameMode.mode,frameMode.warm,layer);
        if (!started) statusText = "Falha ao iniciar processo nativo";
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        if(layer!=null)layer.parent(surfaceView.getSurfaceControl());
        nativeSetSurface(holder.getSurface(), holder.getSurfaceFrame().width(), holder.getSurfaceFrame().height());
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if(layer!=null)layer.parent(surfaceView.getSurfaceControl());
        nativeSetSurface(holder.getSurface(), width, height);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        if(layer!=null)layer.parent(null);
        nativeSetSurface(null, 0, 0);
    }

    @Override
    protected void onDestroy() {
        handler.removeCallbacks(ticker);
        if (started) {
            nativeStopGame();
        }
        if(layer!=null)layer.parent(null);
        super.onDestroy();
    }

    private void pushPadState() {
        if (!started) return;
        StringBuilder sb = new StringBuilder();
        for (String b : hwButtons) sb.append(b).append(' ');
        for (String b : touchButtons) sb.append(b).append(' ');
        int lx = (Math.abs(touchLx - 128) > Math.abs(hwLx - 128)) ? touchLx : hwLx;
        int ly = (Math.abs(touchLy - 128) > Math.abs(hwLy - 128)) ? touchLy : hwLy;
        int rx = (Math.abs(touchRx - 128) > Math.abs(hwRx - 128)) ? touchRx : hwRx;
        int ry = (Math.abs(touchRy - 128) > Math.abs(hwRy - 128)) ? touchRy : hwRy;
        int l2 = (touchButtons.contains("l2") || hwButtons.contains("l2")) ? 255 : hwL2;
        int r2 = (touchButtons.contains("r2") || hwButtons.contains("r2")) ? 255 : hwR2;
        if (lx != 128) sb.append("lx=").append(lx).append(' ');
        if (ly != 128) sb.append("ly=").append(ly).append(' ');
        if (rx != 128) sb.append("rx=").append(rx).append(' ');
        if (ry != 128) sb.append("ry=").append(ry).append(' ');
        if (l2 > 0) sb.append("l2=").append(l2).append(' ');
        if (r2 > 0) sb.append("r2=").append(r2).append(' ');
        String out = sb.toString();
        if (!out.equals(lastPadSent)) {
            lastPadSent = out;
            nativeUpdatePad(out);
        }
    }

    private static String mapKey(int keyCode) {
        switch (keyCode) {
            case KeyEvent.KEYCODE_BUTTON_A: return "cross";
            case KeyEvent.KEYCODE_BUTTON_B: return "circle";
            case KeyEvent.KEYCODE_BUTTON_X: return "square";
            case KeyEvent.KEYCODE_BUTTON_Y: return "triangle";
            case KeyEvent.KEYCODE_BUTTON_L1: return "l1";
            case KeyEvent.KEYCODE_BUTTON_R1: return "r1";
            case KeyEvent.KEYCODE_BUTTON_L2: return "l2";
            case KeyEvent.KEYCODE_BUTTON_R2: return "r2";
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return "l3";
            case KeyEvent.KEYCODE_BUTTON_THUMBR: return "r3";
            case KeyEvent.KEYCODE_BUTTON_START: return "options";
            case KeyEvent.KEYCODE_BUTTON_SELECT:
            case KeyEvent.KEYCODE_BUTTON_13:
            case KeyEvent.KEYCODE_BUTTON_14:
            case KeyEvent.KEYCODE_BUTTON_15:
            case KeyEvent.KEYCODE_BUTTON_MODE:
                return "touchpad";
            case KeyEvent.KEYCODE_DPAD_UP: return "up";
            case KeyEvent.KEYCODE_DPAD_DOWN: return "down";
            case KeyEvent.KEYCODE_DPAD_LEFT: return "left";
            case KeyEvent.KEYCODE_DPAD_RIGHT: return "right";
            default: return null;
        }
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        String btn = mapKey(keyCode);
        if (btn != null) {
            hwButtons.add(btn);
            pushPadState();
            return true;
        }

        return super.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        String btn = mapKey(keyCode);
        if (btn != null) {
            hwButtons.remove(btn);
            pushPadState();
            return true;
        }
        return super.onKeyUp(keyCode, event);
    }

    private static int axisToByte(float v) {
        if (Math.abs(v) < 0.12f) return 128;
        int iv = Math.round((v * 0.5f + 0.5f) * 255.0f);
        return Math.max(0, Math.min(255, iv));
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if ((event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
            && event.getAction() == MotionEvent.ACTION_MOVE) {
            hwLx = axisToByte(event.getAxisValue(MotionEvent.AXIS_X));
            hwLy = axisToByte(event.getAxisValue(MotionEvent.AXIS_Y));
            hwRx = axisToByte(event.getAxisValue(MotionEvent.AXIS_Z));
            hwRy = axisToByte(event.getAxisValue(MotionEvent.AXIS_RZ));
            float l2f = Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE));
            float r2f = Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS));
            hwL2 = Math.max(0, Math.min(255, Math.round(l2f * 255.0f)));
            hwR2 = Math.max(0, Math.min(255, Math.round(r2f * 255.0f)));
            if (hwL2 > 30) hwButtons.add("l2"); else hwButtons.remove("l2");
            if (hwR2 > 30) hwButtons.add("r2"); else hwButtons.remove("r2");

            float hx = event.getAxisValue(MotionEvent.AXIS_HAT_X);
            float hy = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            if (hx < -0.5f) hwButtons.add("left"); else hwButtons.remove("left");
            if (hx > 0.5f) hwButtons.add("right"); else hwButtons.remove("right");
            if (hy < -0.5f) hwButtons.add("up"); else hwButtons.remove("up");
            if (hy > 0.5f) hwButtons.add("down"); else hwButtons.remove("down");
            pushPadState();
            return true;
        }
        return super.onGenericMotionEvent(event);
    }

    private static class Btn {
        String id, label;
        float cx, cy, r;
        int color;
        Btn(String id, String label, float cx, float cy, float r, int color) {
            this.id = id; this.label = label; this.cx = cx; this.cy = cy; this.r = r; this.color = color;
        }
    }

    private class OverlayView extends View {
        private final Paint pFill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pText = new Paint(Paint.ANTI_ALIAS_FLAG);
        private Btn[] btns = new Btn[0];
        private float lStickX, lStickY, rStickX, rStickY, stickR;
        private int lPtr = -1, rPtr = -1;
        private float lKnobX, lKnobY, rKnobX, rKnobY;
        private final Map<Integer, String> ptrBtns = new HashMap<>();

        OverlayView(Context ctx) {
            super(ctx);
            pStroke.setStyle(Paint.Style.STROKE);
            pStroke.setStrokeWidth(3.5f);
            pText.setTextAlign(Paint.Align.CENTER);
        }

        @Override
        protected void onSizeChanged(int w, int h, int oldw, int oldh) {
            float u = h / 100.0f;
            stickR = 12.5f * u;
            lStickX = 16f * u; lStickY = h - 22f * u;
            rStickX = w - 45f * u; rStickY = h - 19f * u;
            lKnobX = lStickX; lKnobY = lStickY;
            rKnobX = rStickX; rKnobY = rStickY;

            float fx = w - 17.5f * u, fy = h - 26f * u, fd = 11.2f * u, fr = 5.4f * u;
            float dx = 16f * u, dy = 34f * u, dd = 8.5f * u, dr = 4.2f * u;
            btns = new Btn[] {
                new Btn("triangle", "\u25B3", fx, fy - fd, fr, Color.argb(115, 70, 210, 140)),
                new Btn("circle", "\u25CB", fx + fd, fy, fr, Color.argb(115, 235, 90, 90)),
                new Btn("cross", "\u2715", fx, fy + fd, fr, Color.argb(115, 90, 160, 245)),
                new Btn("square", "\u25A1", fx - fd, fy, fr, Color.argb(115, 220, 110, 210)),

                new Btn("l1", "L1", 10f * u, 16f * u, 5.2f * u, Color.argb(110, 180, 180, 200)),
                new Btn("l2", "L2", 22f * u, 16f * u, 5.2f * u, Color.argb(110, 180, 180, 200)),
                new Btn("r1", "R1", w - 10f * u, 16f * u, 5.2f * u, Color.argb(110, 180, 180, 200)),
                new Btn("r2", "R2", w - 22f * u, 16f * u, 5.2f * u, Color.argb(110, 180, 180, 200)),

                new Btn("up", "\u25B2", dx, dy - dd, dr, Color.argb(95, 190, 190, 190)),
                new Btn("down", "\u25BC", dx, dy + dd, dr, Color.argb(95, 190, 190, 190)),
                new Btn("left", "\u25C0", dx - dd, dy, dr, Color.argb(95, 190, 190, 190)),
                new Btn("right", "\u25B6", dx + dd, dy, dr, Color.argb(95, 190, 190, 190)),

                new Btn("touchpad", "TOUCH", w * 0.41f, 8.5f * u, 5.0f * u, Color.argb(115, 90, 200, 230)),
                new Btn("options", "OPT", w * 0.59f, 8.5f * u, 4.6f * u, Color.argb(105, 160, 160, 160)),
                new Btn("l3", "L3", 36f * u, h - 12f * u, 4.2f * u, Color.argb(90, 160, 160, 160)),
                new Btn("r3", "R3", w - 35f * u, 16f * u, 4.2f * u, Color.argb(90, 160, 160, 160)),
                new Btn("_hud", "HUD", 8f * u, 6.5f * u, 3.8f * u, Color.argb(90, 100, 180, 255)),
                new Btn("_res", RES_LABELS[resIdx], w - 8f * u, 6.5f * u, 4.0f * u, Color.argb(105, 255, 175, 70)),
            };
        }

        void clearTouch(){
            ptrBtns.clear(); lPtr=rPtr=-1;
            touchLx=touchLy=touchRx=touchRy=128;
            lKnobX=lStickX;lKnobY=lStickY;rKnobX=rStickX;rKnobY=rStickY;
            rebuildTouchButtons();
        }
        private void rebuildTouchButtons() {
            touchButtons.clear();
            for (String b : ptrBtns.values()) {
                if (!b.startsWith("_")) touchButtons.add(b);
            }
            pushPadState();
            invalidate();
        }

        private void updateStick(int which, float px, float py) {
            float cx = (which == 0) ? lStickX : rStickX;
            float cy = (which == 0) ? lStickY : rStickY;
            float dx = px - cx, dy = py - cy;
            float dist = (float)Math.hypot(dx, dy);
            if (dist > stickR) {
                dx = dx * stickR / dist;
                dy = dy * stickR / dist;
            }
            int ax = Math.max(0, Math.min(255, Math.round((dx / stickR * 0.5f + 0.5f) * 255f)));
            int ay = Math.max(0, Math.min(255, Math.round((dy / stickR * 0.5f + 0.5f) * 255f)));
            if (which == 0) {
                lKnobX = cx + dx; lKnobY = cy + dy;
                touchLx = ax; touchLy = ay;
            } else {
                rKnobX = cx + dx; rKnobY = cy + dy;
                touchRx = ax; touchRy = ay;
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent ev) {
            if (restartPending) {
                if (ev.getActionMasked() == MotionEvent.ACTION_DOWN) {
                    leave(resIdx);
                }
                return true;
            }
            if(attached)return true;
            int action = ev.getActionMasked();
            int idx = ev.getActionIndex();
            int pid = ev.getPointerId(idx);

            if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
                float x = ev.getX(idx), y = ev.getY(idx);
                for (Btn b : btns) {
                    if(attached)continue; if (!showTouch && !b.id.equals("_hud") && !b.id.equals("_res")) continue;
                    float dx = x - b.cx, dy = y - b.cy;
                    if (dx * dx + dy * dy <= (b.r * 1.25f) * (b.r * 1.25f)) {
                        if (b.id.equals("_hud")) {
                            manualHidden=!manualHidden;showTouch=!manualHidden;clearTouch();
                            invalidate();
                            return true;
                        }
                        if (b.id.equals("_res")) {
                            resolution();
                            return true;
                        }
                        ptrBtns.put(pid, b.id);
                        rebuildTouchButtons();
                        return true;
                    }
                }
                if (showTouch) {
                    if (lPtr < 0 && Math.hypot(x - lStickX, y - lStickY) <= stickR * 1.6f) {
                        lPtr = pid;
                        updateStick(0, x, y);
                        pushPadState();
                        invalidate();
                        return true;
                    }
                    if (rPtr < 0 && Math.hypot(x - rStickX, y - rStickY) <= stickR * 1.6f) {
                        rPtr = pid;
                        updateStick(1, x, y);
                        pushPadState();
                        invalidate();
                        return true;
                    }
                }
            } else if (action == MotionEvent.ACTION_MOVE) {
                boolean changed = false;
                for (int i = 0; i < ev.getPointerCount(); ++i) {
                    int id = ev.getPointerId(i);
                    if (id == lPtr) { updateStick(0, ev.getX(i), ev.getY(i)); changed = true; }
                    else if (id == rPtr) { updateStick(1, ev.getX(i), ev.getY(i)); changed = true; }
                }
                if (changed) { pushPadState(); invalidate(); }
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP || action == MotionEvent.ACTION_CANCEL) {
                if (action == MotionEvent.ACTION_CANCEL) {
                    ptrBtns.clear(); lPtr = -1; rPtr = -1;
                    touchLx = 128; touchLy = 128; touchRx = 128; touchRy = 128;
                    lKnobX = lStickX; lKnobY = lStickY; rKnobX = rStickX; rKnobY = rStickY;
                    rebuildTouchButtons();
                    return true;
                }
                if (pid == lPtr) {
                    lPtr = -1; touchLx = 128; touchLy = 128; lKnobX = lStickX; lKnobY = lStickY;
                    pushPadState(); invalidate();
                } else if (pid == rPtr) {
                    rPtr = -1; touchRx = 128; touchRy = 128; rKnobX = rStickX; rKnobY = rStickY;
                    pushPadState(); invalidate();
                } else if (ptrBtns.remove(pid) != null) {
                    rebuildTouchButtons();
                }
            }
            return true;
        }

        @Override
        protected void onDraw(Canvas c) {
            float u = getHeight() / 100.0f;
            pText.setTextSize(3.2f * u);
            pText.setColor(Color.argb(210, 255, 255, 255));
            if(displayFps || !started) c.drawText(statusText, getWidth() * 0.5f, 3.8f * u, pText);

            if (showTouch) {
                // Left stick + Right stick
                pStroke.setColor(Color.argb(120, 255, 255, 255));
                pFill.setColor(Color.argb(45, 255, 255, 255));
                c.drawCircle(lStickX, lStickY, stickR, pFill);
                c.drawCircle(lStickX, lStickY, stickR, pStroke);
                pFill.setColor(Color.argb(145, 255, 255, 255));
                c.drawCircle(lKnobX, lKnobY, stickR * 0.42f, pFill);

                pFill.setColor(Color.argb(45, 255, 255, 255));
                c.drawCircle(rStickX, rStickY, stickR, pFill);
                c.drawCircle(rStickX, rStickY, stickR, pStroke);
                pFill.setColor(Color.argb(145, 255, 255, 255));
                c.drawCircle(rKnobX, rKnobY, stickR * 0.42f, pFill);
            }

            for (Btn b : btns) {
                if(attached)continue; if (!showTouch && !b.id.equals("_hud") && !b.id.equals("_res")) continue;
                boolean pressed = touchButtons.contains(b.id);
                pFill.setColor(pressed ? Color.argb(210, 255, 255, 255) : b.color);
                pStroke.setColor(Color.argb(160, 255, 255, 255));
                c.drawCircle(b.cx, b.cy, b.r, pFill);
                c.drawCircle(b.cx, b.cy, b.r, pStroke);
                pText.setTextSize(b.r * 0.72f);
                pText.setColor(pressed ? Color.BLACK : Color.WHITE);
                c.drawText(b.label, b.cx, b.cy + b.r * 0.25f, pText);
            }
        }
    }
}
