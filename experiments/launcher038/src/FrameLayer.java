package com.sop.recomp;

import android.hardware.HardwareBuffer;
import android.hardware.SyncFence;
import android.util.Log;
import android.view.SurfaceControl;
import java.time.Duration;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.Consumer;

/** Android 13+ only. A child of the game SurfaceView, never of the touch HUD. */
final class FrameLayer {
    private static final String TAG = "SopDirect";
    private static final ExecutorService releases = Executors.newSingleThreadExecutor(
        r -> new Thread(r, "SopRelease"));
    private SurfaceControl parent, layer;
    private boolean disabled;

    // A duplicate of the originating SOCK_SEQPACKET fd belongs to exactly one ticket.
    // A late callback must never release the same slot in a different game session.
    private static native void releaseSlot(int fd, int generation, int index, long frame, boolean safe);

    private static final class Ticket implements Consumer<SyncFence> {
        private final int fd, generation, index;
        private final long frame;
        private final java.util.concurrent.atomic.AtomicBoolean done =
            new java.util.concurrent.atomic.AtomicBoolean();
        Ticket(int socket, int gen, int slot, long number) {
            fd=socket; generation=gen; index=slot; frame=number;
        }
        void abort() {
            if(done.compareAndSet(false,true)) releaseSlot(fd,generation,index,frame,false);
        }
        @Override public void accept(SyncFence fence) {
            if(!done.compareAndSet(false,true)) {
                if(fence!=null)fence.close();
                return;
            }
            // Never wait in a compositor callback or on the UI thread.
            releases.execute(() -> {
                boolean safe=false;
                try (SyncFence f=fence) {
                    safe=f==null || !f.isValid() || f.await(Duration.ofSeconds(2));
                } catch(RuntimeException e) {
                    Log.e(TAG,"Release fence failed",e);
                } finally {
                    releaseSlot(fd,generation,index,frame,safe);
                }
            });
        }
    }

    synchronized void parent(SurfaceControl next) {
        if(parent!=next)clear();
        parent=next;
    }
    synchronized void clear() {
        if(layer==null)return;
        try(SurfaceControl.Transaction t=new SurfaceControl.Transaction()) {
            t.setBuffer(layer,null).setVisibility(layer,false).reparent(layer,null).apply();
        } catch(RuntimeException e) {
            disabled=true;
            Log.w(TAG,"Layer already detached",e);
        } finally {
            layer.release();
            layer=null;
        }
    }

    // 0 = caller still owns descriptor and should draw with EGL
    // 1 = compositor owns the ticket, -1 = error after handoff
    synchronized int present(HardwareBuffer image,int socket,int generation,int index,long frame) {
        if(disabled || parent==null || !parent.isValid())return 0;
        Ticket ticket=null;
        try(SurfaceControl.Transaction t=new SurfaceControl.Transaction()) {
            if(layer==null) {
                layer=new SurfaceControl.Builder().setParent(parent).setName("SOP game frame")
                        .setOpaque(true).build();
                t.setLayer(layer,1).setOpaque(layer,true).setVisibility(layer,true);
            }
            // The renderer has already waited for the acquire fence.
            ticket=new Ticket(socket,generation,index,frame);
            t.setBuffer(layer,image,null,ticket);
            t.apply();
            return 1;
        } catch(RuntimeException e) {
            disabled=true;
            Log.e(TAG,"Buffer transaction failed",e);
            if(ticket!=null)ticket.abort();
            clear();
            return ticket==null?0:-1;
        }
    }
}
