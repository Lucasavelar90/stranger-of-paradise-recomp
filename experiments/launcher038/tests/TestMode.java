package com.sop.recomp;
public class TestMode {
    static void check(boolean value){if(!value)throw new AssertionError();}
    public static void main(String[] args){
        FrameMode f=new FrameMode();
        f.select(25);f.updateThermal(0,0);check(!f.warm);
        f.updateThermal(1,5);check(f.warm);
        f.updateThermal(0,15);f.updateThermal(0,30014);check(f.warm);
        f.updateThermal(2,30015);f.updateThermal(0,31000);f.updateThermal(0,32000);check(f.warm);
        f.live=20;check(f.caption().contains("térmico"));
        f.live=-1;check(f.caption().contains("Vídeo"));
        f.updateThermal(0,61000);check(!f.warm);
        f.select(30);f.live=30;check(f.mode==30 && f.caption().contains("30"));
        f.updateThermal(1,62000);check(f.warm && f.mode==30);
        check(FrameMode.VALUES.length==FrameMode.LABELS.length);
        for(int x:FrameMode.VALUES){f.select(x);check(f.mode==x);}
        f.select(90);check(f.mode==0);
        System.out.println("PASS thermal policy and live status");
    }
}
