package com.sop.recomp;
import android.content.Context;
import java.io.*;
import java.security.MessageDigest;
import java.nio.file.*;

final class LocationTitles {
    private static final String INDEX="ScreenLayout.rdb", EXTRA=INDEX+".bin_0";
    private static byte[] read(InputStream raw,int size)throws IOException{
        try(DataInputStream in=new DataInputStream(raw)){
            byte[] b=new byte[size];
            in.readFully(b);
            if(in.read()!=-1)throw new IOException("Tamanho inesperado");
            return b;
        }
    }
    private static void check(byte[] data,String digest)throws Exception{
        byte[] h=MessageDigest.getInstance("SHA-256").digest(data);
        for(int i=0;i<h.length;i++)
            if((h[i]&255)!=Integer.parseInt(digest.substring(i*2,i*2+2),16))
                throw new IOException("Versão de ScreenLayout incompatível");
    }
    private static void publish(File dir,String name,byte[] data,String digest)throws Exception{
        check(data,digest);
        try(FileOutputStream out=new FileOutputStream(new File(dir,name))){
            out.write(data);out.getFD().sync();
        }
    }
    static void install(Context c){
        try{
            File root=new File(c.getFilesDir(),"sop-pt");
            File dest=new File(root,"titles03"),tmp=new File(root,"titles03.part");
            if(dest.isDirectory())return;
            File orig=new File(c.getExternalFilesDir(null),"app0/motor_package_ps4");
            byte[] ix=read(new FileInputStream(new File(orig,INDEX)),471528);
            check(ix,"65d40a2442092b5fcd37ff099e5e9622714bcd7eabf66cfd5369bf8b9df074bd");
            try(DataInputStream patch=new DataInputStream(c.getAssets().open("labels/entries"))){
                for(int i=0;i<17;i++)patch.readFully(ix,patch.readInt(),104);
                if(patch.read()!=-1)throw new IOException("Índice de títulos inesperado");
            }
            byte[] bin=read(new FileInputStream(new File(orig,EXTRA)),6355088);
            check(bin,"823be482c7f4df225f87cfc83f7afbcfea664fb8715916dba7a138b279014773");
            byte[] tail=read(c.getAssets().open("labels/titles"),932374);
            byte[] joined=java.util.Arrays.copyOf(bin,bin.length+tail.length);
            System.arraycopy(tail,0,joined,bin.length,tail.length);
            SaveStore.mkdir(tmp);
            publish(tmp,INDEX,ix,"2c938b7703cb0855280ccd24d0301c2a109c821e37ec8ba25b7483f97cf5bf91");
            publish(tmp,EXTRA,joined,"b762fc2906af531728afaec819ff4d9ce92bcdf421f9ac2c29ef8e0f72368014");
            Files.move(tmp.toPath(),dest.toPath(),StandardCopyOption.ATOMIC_MOVE);
        }catch(Exception ex){
            android.util.Log.w("SOP","Títulos das áreas mantidos no idioma original",ex);
        }
    }
}
