package com.sop.recomp;

// Apply thermal hysteresis to gameplay only. Films ignore the gameplay target.
final class FrameMode {
    static final int[] VALUES={20,25,30,0};
    static final String[] LABELS={"20 FPS","25 auto","30 FPS","Livre"};
    int mode, live;
    boolean warm;
    private long coolSince=-1;
    void select(int value) {mode=value==20||value==25||value==30?value:0;}
    void updateThermal(int level,long now) {
        if(level!=0) {
            coolSince=-1;
            if(level>0)warm=true;
        } else if(warm) {
            if(coolSince<0)coolSince=now;
            if(now-coolSince>=30000){warm=false;coolSince=-1;}
        }
    }
    String caption() {
        if(live<0)return "   ·   Vídeo";
        if(live==20&&mode==25)return "   ·   20 térmico";
        return live>0?"   ·   Limite "+live:"   ·   Livre";
    }
}
