package com.sop.recomp;

import java.io.*;
import java.nio.file.*;
import java.nio.charset.StandardCharsets;
import java.security.*;
import java.util.*;
import java.util.zip.*;

/** Private save archives. Only use when the native game has exited. */
final class SaveStore {
    final File live, vault, old, stage;
    private static final long LIMIT=4L*1024*1024*1024;
    private static final String TRAILER="SOP-SHA256-v1";
    private static final int MAX_AUTO=5;
    SaveStore(File files) {
        File user=new File(files,"user");
        live=new File(user,"savedata");
        vault=new File(files,"save-vault");
        old=new File(user,".sop-previous");
        stage=new File(user,".sop-restore");
    }
    static void check(boolean ok,String message) throws IOException {
        if (!ok) throw new IOException(message);
    }
    static void mkdir(File f) throws IOException {
        check(!Files.isSymbolicLink(f.toPath()) && (f.isDirectory() || f.mkdirs()),"Pasta indisponível: "+f.getName());
    }
    private static File[] files(File f) throws IOException {
        File[] a=f.listFiles();
        check(a!=null,"Não foi possível ler "+f.getName());
        Arrays.sort(a);
        return a;
    }
    private static void discard(File f) throws IOException {
        if (!Files.isSymbolicLink(f.toPath()) && f.isDirectory()) for(File c:files(f)) discard(c);
        Files.deleteIfExists(f.toPath());
    }
    private static void move(File a,File b) throws IOException {
        check(!b.exists(),"Destino ocupado");
        Files.move(a.toPath(),b.toPath(),StandardCopyOption.ATOMIC_MOVE);
    }
    void recover() throws IOException {
        mkdir(live.getParentFile()); mkdir(vault);
        for(File f:new File[]{live,old,stage}) check(!Files.isSymbolicLink(f.toPath()),"Pasta de jogo inválida");
        if(old.exists()){
            if(!live.exists()) move(old,live);
            else discard(old); // commit finished, pre-restore archive already verified
        }
        if(stage.exists()) discard(stage);
        for(File f:files(vault)) if(f.getName().endsWith(".part")) discard(f);
    }
    List<File> list() throws IOException {
        List<File> a=new ArrayList<>();
        for(File f:files(vault)) if(f.isFile() && f.getName().matches("[0-9]+-(auto|manual|antes|importado)-[0-9a-f]+\\.zip")) a.add(f);
        Collections.reverse(a);
        return a;
    }
    static String kind(File f){return f.getName().split("-")[1];}
    static long date(File f){return Long.parseLong(f.getName().split("-")[0]);}
    static MessageDigest sha(){
        try{return MessageDigest.getInstance("SHA-256");}catch(NoSuchAlgorithmException e){throw new AssertionError(e);}
    }
    private static void header(MessageDigest hash,String name) {
        hash.update(name.getBytes(StandardCharsets.UTF_8));hash.update((byte)0);
    }
    private static final class Transfer {
        final MessageDigest digest=sha();
        final byte[] buf=new byte[128*1024];
        int count; long bytes;
        void copy(String name,InputStream in,OutputStream out) throws IOException {
            header(digest,name);
            MessageDigest data=sha();
            int n;
            while((n=in.read(buf))!=-1){
                bytes+=n;check(bytes<=LIMIT,"Dados acima do limite de 4 GB");
                if(out!=null)out.write(buf,0,n);
                data.update(buf,0,n);
            }
            digest.update(data.digest());count++;
        }
        void pack(File root,String prefix,ZipOutputStream zip) throws IOException {
            for(File f:files(root)){
                check(!Files.isSymbolicLink(f.toPath()),"Link no save");
                String path=prefix+f.getName()+(f.isDirectory()?"/":"");
                ZipEntry e=new ZipEntry(path);e.setTime(f.lastModified());zip.putNextEntry(e);
                if(f.isDirectory()){
                    header(digest,path);zip.closeEntry();pack(f,path,zip);
                } else {
                    check(f.isFile(),"Entrada de save inválida");
                    try(FileInputStream in=new FileInputStream(f)){copy(path,in,zip);}
                    zip.closeEntry();
                }
            }
        }
    }
    // Validate the central directory and every payload. Never extract onto a live save.
    static byte[] scan(File file,File dest) throws IOException {
        Transfer t=new Transfer();Set<String> names=new HashSet<>();
        try(ZipFile zip=new ZipFile(file)){
            check(zip.size()<=20000,"Muitas entradas");
            byte[] expected=null;
            Enumeration<? extends ZipEntry> it=zip.entries();
            while(it.hasMoreElements()){
                ZipEntry e=it.nextElement();String name=e.getName();
                check(names.add(name),"Entrada duplicada");
                if(name.equals(TRAILER)){
                    check(e.getSize()==32,"Assinatura do backup inválida");
                    expected=new byte[32];
                    try(DataInputStream in=new DataInputStream(zip.getInputStream(e))){in.readFully(expected);check(in.read()==-1,"Dados excedentes");}
                    continue;
                }
                check(name.startsWith("dados/") && name.length()>6 && name.indexOf('\\')<0 && name.indexOf(':')<0,"Arquivo incompatível");
                String relative=name.substring(6);
                for(String part:relative.split("/"))check(!part.isEmpty()&&!part.equals("..")&&!part.equals("."),"Caminho inválido");
                File target=dest==null?null:new File(dest,relative);
                if(target!=null)check(target.getCanonicalPath().startsWith(dest.getCanonicalPath()+File.separator),"Caminho externo");
                if(e.isDirectory()){
                    header(t.digest,name); if(target!=null)mkdir(target); continue;
                }
                if(target!=null){mkdir(target.getParentFile());check(target.createNewFile(),"Conflito no backup");}
                try(InputStream in=zip.getInputStream(e);FileOutputStream out=target==null?null:new FileOutputStream(target)){
                    t.copy(name,in,out);
                    if(out!=null)out.getFD().sync();
                }
                if(target!=null&&e.getTime()>0) target.setLastModified(e.getTime());
            }
            byte[] sum=t.digest.digest();
            check(expected!=null && t.count>0 && t.bytes>0 && MessageDigest.isEqual(expected,sum),"Backup incompleto ou corrompido");
            return sum;
        }
    }
    private File commit(File part,String type,byte[] sum) throws IOException {
        String id=new java.math.BigInteger(1,sum).toString(16);
        File result=new File(vault,System.currentTimeMillis()+"-"+type+"-"+id+".zip");
        move(part,result);
        if(type.equals("auto")){
            int kept=0;
            for(File f:list())if(kind(f).equals("auto") && ++kept>MAX_AUTO) f.delete();
        }
        return result;
    }
    File backup(String type) throws IOException {
        recover();
        if(!live.isDirectory())return null;
        Transfer t=new Transfer();
        File part=File.createTempFile("save",".part",vault);
        try{
            byte[] hash;
            try(FileOutputStream out=new FileOutputStream(part);ZipOutputStream zip=new ZipOutputStream(new BufferedOutputStream(out,131072))){
                zip.setLevel(1);t.pack(live,"dados/",zip);
                if(t.count==0)return null;
                hash=t.digest.digest();
                zip.putNextEntry(new ZipEntry(TRAILER));zip.write(hash);zip.closeEntry();
                zip.finish();zip.flush();out.getFD().sync();
            }
            if(type.equals("auto")){
                String suffix="-"+new java.math.BigInteger(1,hash).toString(16)+".zip";
                for(File f:list())if(kind(f).equals("auto")&&f.getName().endsWith(suffix)){
                    try{if(MessageDigest.isEqual(hash,scan(f,null)))return f;}catch(IOException damaged){break;}
                }
            }
            check(MessageDigest.isEqual(hash,scan(part,null)),"Falha na conferência da cópia");
            return commit(part,type,hash);
        }finally{part.delete();}
    }
    void restore(File archive) throws IOException {
        recover();
        check(list().contains(archive),"Cópia indisponível");
        backup("antes");
        mkdir(stage);
        try{
            scan(archive,stage);
            if(live.exists())move(live,old);
            try{move(stage,live);}catch(IOException ex){
                if(!live.exists()&&old.exists())move(old,live);
                throw ex;
            }
        }finally{if(stage.exists())discard(stage);}
        if(old.exists())discard(old);
    }
    File importZip(InputStream in) throws IOException {
        recover(); File temp=File.createTempFile("import",".part",vault);
        try {
            try(FileOutputStream out=new FileOutputStream(temp)){
                new Transfer().copy("import",in,out);out.getFD().sync();
            }
            return commit(temp,"importado",scan(temp,null));
        } finally {temp.delete();}
    }
    void export(File archive,OutputStream out)throws IOException{
        check(list().contains(archive),"Cópia indisponível");scan(archive,null);
        try(FileInputStream in=new FileInputStream(archive)){new Transfer().copy("export",in,out);out.flush();}
    }
}
