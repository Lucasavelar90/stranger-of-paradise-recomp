package com.sop.recomp;
import android.content.Context;
import java.io.*;
import java.util.*;
import java.security.*;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

final class Language {
    static void install(Context app)throws IOException {
        File root=new File(app.getFilesDir(),"sop-pt");
        SaveStore.mkdir(root);
        String[] names=app.getAssets().list("pt");
        SaveStore.check(names!=null && names.length==29,"Pacote de idioma incompleto");
        for(String name:names){
            SaveStore.check(name.matches("mes_[a-z0-9_]+_esp\\.bin"),"Tabela de idioma inválida");
            File target=new File(root,name);
            byte[] data=read(app.getAssets().open("pt/"+name));
            if(target.isFile()&&target.length()==data.length&&Arrays.equals(read(new FileInputStream(target)),data))continue;
            File tmp=new File(root,name+".part");
            try(FileOutputStream out=new FileOutputStream(tmp)){out.write(data);out.getFD().sync();}
            Files.move(tmp.toPath(),target.toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
        }
    }
    private static byte[] read(InputStream in)throws IOException {
        try(InputStream s=in;ByteArrayOutputStream b=new ByteArrayOutputStream()){
            byte[] buf=new byte[16384];int n;
            while((n=s.read(buf))!=-1)b.write(buf,0,n);
            return b.toByteArray();
        }
    }
}
