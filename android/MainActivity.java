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
import android.hardware.input.InputManager;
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

public class MainActivity extends Activity implements SurfaceHolder.Callback {
    static {
        System.loadLibrary("player");
    }

    private native void nativeSetSurface(Surface surface, int w, int h);
    private native boolean nativeStartGame(String nativeDir, String filesDir, String extDir);
    private native void nativeUpdatePad(String state);
    private native void nativeSetFlipY(boolean flip);
    private native float nativeGetFps();
    private native long nativeGetFrames();
    private native void nativeStopGame();
    private native boolean nativeGameExited();
    private boolean restartPending;

    private SurfaceView surfaceView;
    private OverlayView overlayView;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private boolean started = false;
    static boolean padPresent(){
        for(int id:InputDevice.getDeviceIds()){
            InputDevice d=InputDevice.getDevice(id);
            if(d!=null&&!d.isVirtual()&&(d.supportsSource(InputDevice.SOURCE_GAMEPAD)||d.supportsSource(InputDevice.SOURCE_JOYSTICK)))return true;
        }
        return false;
    }
    private boolean showTouch = true;
    private boolean connected;
    private void syncDevices(boolean reset) {
        boolean present = padPresent();
        if (reset) {
            hwButtons.clear();
            hwLx = hwLy = hwRx = hwRy = 128;
            hwL2 = hwR2 = 0;
            pushPadState();
        }
        if (connected != present) {
            connected = present;
            showTouch = !present;
            overlayView.clearTouch();
        }
    }
    private final InputManager.InputDeviceListener pads = new InputManager.InputDeviceListener() {
        public void onInputDeviceAdded(int id) { syncDevices(false); }
        public void onInputDeviceChanged(int id) { syncDevices(false); }
        public void onInputDeviceRemoved(int id) { syncDevices(true); }
    };

    @Override protected void onResume() {
        super.onResume();
        getSystemService(InputManager.class).registerInputDeviceListener(pads, handler);
        syncDevices(true);
    }

    @Override protected void onPause() {
        getSystemService(InputManager.class).unregisterInputDeviceListener(pads);
        overlayView.clearTouch();
        syncDevices(true);
        super.onPause();
    }
    private static final int[][] RES_MODES = {{1280, 720}, {960, 540}, {854, 480}, {640, 360}};
    private static final String[] RES_LABELS = {"720p", "540p", "480p", "360p"};
    private int resIdx = 0;
    private int activeRes;
    private boolean controllerLab;
    private String lastInput = "";
    private long lastInputAt;
    private String resToast = "";
    private long resToastUntil = 0;
    private String statusText = "Checking local files...";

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
                statusText = "Runtime stopped. Tap to retry.";
            } else if (!started && !restartPending) {
                tryStart();
            } else if (started) {
                float fps = nativeGetFps();
                long frames = nativeGetFrames();
                if (System.currentTimeMillis() < resToastUntil && !resToast.isEmpty()) {
                    statusText = resToast;
                } else {
                    statusText = String.format("FPS: %.1f | %s | Frames: %d", fps, RES_LABELS[activeRes], frames);
                }
            }
            if (overlayView != null) overlayView.invalidate();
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
        SharedPreferences prefs = getSharedPreferences("sop_cfg", MODE_PRIVATE);
        resIdx = Math.max(0, Math.min(RES_MODES.length - 1, prefs.getInt("res_idx", 0)));
        activeRes = resIdx;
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
        if (started || controllerLab) return;
        File libraries = new File(getApplicationInfo().nativeLibraryDir);
        if (!new File(libraries, "libbb_probe.so").isFile()) {
            controllerLab = true;
            statusText = "SOP    /    CONTROLLER LAB                                      ARM64     •     0.3.8-lab";
            overlayView.invalidate();
            return;
        }
        File filesDir = getFilesDir();
        File extDir = getExternalFilesDir(null);
        File aot = new File(filesDir, "libbbaot.so");
        File boot = new File(filesDir, "boot-linked.bin");
        File content = new File(filesDir, "content.bin");
        File setpc = new File(filesDir, "setpc-inline.bin");
        File app0 = extDir != null ? new File(extDir, "app0") : null;

        if (!aot.exists() || !boot.exists() || !content.exists() || !setpc.exists()
            || app0 == null || !app0.isDirectory()) {
            statusText = "Local inputs missing. See BUILD.md for the file layout.";
            return;
        }
        String nativeDir = getApplicationInfo().nativeLibraryDir;
        statusText = "Starting local runtime...";
        started = nativeStartGame(nativeDir, filesDir.getAbsolutePath(), extDir.getAbsolutePath());
        if (!started) statusText = "Native process did not start";
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        nativeSetSurface(holder.getSurface(), holder.getSurfaceFrame().width(), holder.getSurfaceFrame().height());
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        nativeSetSurface(holder.getSurface(), width, height);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        nativeSetSurface(null, 0, 0);
    }

    @Override
    protected void onDestroy() {
        handler.removeCallbacks(ticker);
        if (isFinishing()) {
            nativeStopGame();
        }
        super.onDestroy();
    }

    private void pushPadState() {
        if (!started && !controllerLab) return;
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
            if (controllerLab) {
                if (!out.isEmpty()) {
                    lastInput = out.trim();
                    lastInputAt = android.os.SystemClock.elapsedRealtime();
                    overlayView.postInvalidateDelayed(950);
                }
                overlayView.invalidate();
            } else nativeUpdatePad(out);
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
        if (keyCode == KeyEvent.KEYCODE_BACK && (event.getSource() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD) {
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

        private void clearTouch() {
            ptrBtns.clear();
            lPtr = rPtr = -1;
            touchLx = touchLy = touchRx = touchRy = 128;
            lKnobX = lStickX; lKnobY = lStickY;
            rKnobX = rStickX; rKnobY = rStickY;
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
                    restartPending = false;
                    touchButtons.clear();
                    touchLx = touchLy = touchRx = touchRy = 128;
                    lastPadSent = "";
                    tryStart();
                }
                return true;
            }
            int action = ev.getActionMasked();
            if (action == MotionEvent.ACTION_CANCEL) {
                clearTouch();
                return true;
            }
            int idx = ev.getActionIndex();
            int pid = ev.getPointerId(idx);

            if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
                float x = ev.getX(idx), y = ev.getY(idx);
                for (Btn b : btns) {
                    if (!showTouch && !b.id.equals("_hud") && !b.id.equals("_res")) continue;
                    float dx = x - b.cx, dy = y - b.cy;
                    if (dx * dx + dy * dy <= (b.r * 1.25f) * (b.r * 1.25f)) {
                        if (b.id.equals("_hud")) {
                            showTouch = !showTouch;
                            clearTouch();
                            invalidate();
                            return true;
                        }
                        if (b.id.equals("_res")) {
                            resIdx = (resIdx + 1) % RES_MODES.length;
                            getSharedPreferences("sop_cfg", MODE_PRIVATE).edit().putInt("res_idx", resIdx).apply();
                            writeResCfg();
                            onSizeChanged(getWidth(), getHeight(), getWidth(), getHeight());
                            resToast = "Output: " + RES_LABELS[resIdx] + " (relaunch to apply)";
                            resToastUntil = System.currentTimeMillis() + 4000;
                            statusText = resToast;
                            invalidate();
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
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) {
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
            if (controllerLab) {
                c.drawColor(Color.rgb(9, 19, 31));
                float mid = getWidth() * 0.5f;
                pText.setTextSize(2.3f * u);
                pText.setColor(Color.rgb(146, 171, 193));
                c.drawText("SOP   /   ANDROID      •      ARM64      /      0.3.8-lab", mid, 24*u, pText);
                pText.setTextSize(5.2f * u);
                pText.setColor(Color.WHITE);
                c.drawText("Controller lab", mid, 34*u, pText);
                String shown = lastPadSent.trim();
                if (shown.isEmpty() && android.os.SystemClock.elapsedRealtime()-lastInputAt < 900)
                    shown = lastInput;
                if (shown.isEmpty()) shown = "Press a button or move a stick";
                pText.setTextSize(3.6f*u);
                float maxWidth = getWidth() - 64*u;
                if (pText.measureText(shown) > maxWidth)
                    pText.setTextSize(3.6f*u*maxWidth/pText.measureText(shown));
                pText.setColor(Color.rgb(77, 231, 194));
                c.drawText(shown, mid, 47*u, pText);
                pText.setTextSize(2.7f*u);
                pText.setColor(Color.rgb(201, 215, 231));
                c.drawText("Output " + RES_LABELS[activeRes] + "    /    Next launch "
                    + RES_LABELS[resIdx], mid, 57*u, pText);
                pText.setTextSize(2.35f*u);
                c.drawText("Developer build   •   Game runtime and data excluded", mid, 64*u, pText);
            } else c.drawText(statusText, getWidth() * 0.5f, 3.8f * u, pText);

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
                if (!showTouch && !b.id.equals("_hud") && !b.id.equals("_res")) continue;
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
