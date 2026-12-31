package com.sop.recomp;
import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;
public class SaveTest {
 static void verify(boolean b){if(!b)throw new AssertionError();}
 static void put(File f,String s)throws IOException{f.getParentFile().mkdirs();Files.write(f.toPath(),s.getBytes("UTF-8"));}
 static String read(File f)throws IOException{return new String(Files.readAllBytes(f.toPath()),"UTF-8");}
 public static void main(String[] args)throws Exception{
    File temp=Files.createTempDirectory(Paths.get(args[0]),"test-").toFile();
    SaveStore r=new SaveStore(temp);
    verify(r.backup("auto")==null);
    File save=new File(r.live,"1/CUSA29578/partida.bin");
    File cfg=new File(r.live,"1/CUSA29578/sce_sys/param.sfo");
    put(save,"progresso um");put(cfg,"SOP");
    File first=r.backup("auto");
    verify(r.backup("auto").equals(first));
    File hand=r.backup("manual"); put(save,"nova partida");
    r.restore(first);verify(read(save).equals("progresso um")&&read(cfg).equals("SOP"));
    File prior=r.list().get(0);verify(SaveStore.kind(prior).equals("antes"));
    r.restore(prior);verify(read(save).equals("nova partida"));
    ByteArrayOutputStream b=new ByteArrayOutputStream();r.export(hand,b);
    File again=r.importZip(new ByteArrayInputStream(b.toByteArray()));
    r.restore(again);verify(read(save).equals("progresso um"));
    for(int i=0;i<9;i++){put(save,"slot"+i);r.backup("auto");}
    verify(r.list().stream().filter(f->SaveStore.kind(f).equals("auto")).count()==5);
    verify(hand.exists()&&again.exists()&&prior.exists());
    Files.move(r.live.toPath(),r.old.toPath());
    put(new File(r.stage,"part"),"unfinished");r.recover();verify(read(save).equals("slot8")&&!r.stage.exists());
    byte[] damaged=b.toByteArray();Files.write(again.toPath(),Arrays.copyOf(damaged,damaged.length/2));
    try{r.restore(again);throw new AssertionError();}catch(IOException expected){}
    verify(read(save).equals("slot8"));
    ByteArrayOutputStream bad=new ByteArrayOutputStream();
    try(ZipOutputStream z=new ZipOutputStream(bad)){z.putNextEntry(new ZipEntry("dados/../outside"));z.write(5);z.closeEntry();}
    try{r.importZip(new ByteArrayInputStream(bad.toByteArray()));throw new AssertionError();}catch(IOException expected){}
    verify(read(save).equals("slot8")&&!new File(r.live.getParentFile(),"outside").exists());
    File big=new File(r.live,"1/CUSA29578/large");
    try(RandomAccessFile test=new RandomAccessFile(big,"rw")){test.setLength(107L*1024*1024);}
    File backup=r.backup("manual");put(big,"replaced");r.restore(backup);verify(big.length()==107L*1024*1024);
    System.out.println("PASS: auto, duplicate, manual, restore, undo, export, import, rotation, interruption recovery, corruption, traversal, 107 MiB");
 }
}
