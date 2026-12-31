package com.sop.recomp;

import android.app.*;
import android.os.*;
import android.content.*;
import android.net.Uri;
import android.view.*;
import android.widget.*;
import android.graphics.*;
import android.graphics.drawable.*;
import android.hardware.input.InputManager;
import java.io.*;
import java.util.*;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.text.SimpleDateFormat;

public final class MainActivity extends Activity implements InputManager.InputDeviceListener {
    static final int[][] RES={{1280,720},{960,540},{854,480},{640,360}};
    static final String[] LABEL={"720p","540p","480p","360p"};
    static final int PLAY=51, EXPORT=52, IMPORT=53, RESTART=54;
    static final int GOLD=0xffedcc92, ICE=0xfff2f6fa, DIM=0xffa9bed0, LINE=0xff304355,
        SURFACE=0xff101f2e, TEAL=0xff85dbca, INK=0xff0b1620;
    static final ExecutorService disk=Executors.newSingleThreadExecutor();
    static int frameMode(SharedPreferences prefs){
        int mode=prefs.getInt("sop_frame_mode",prefs.getBoolean("fps20",true)?20:0);
        return mode==30||mode==25||mode==20?mode:0;
    }
    SharedPreferences prefs;
    SaveStore saves;
    TextView play,info,controller;
    LinearLayout page;
    TextView[] tabs=new TextView[2];
    InputManager manager;
    int tab;
    boolean busy,game;
    File exporting;
    java.util.List<File> entries=new ArrayList<>();
    static int index(SharedPreferences p){return Math.max(0,Math.min(RES.length-1,p.getInt("res_idx",0)));}
    static boolean padPresent(){
        for(int id:InputDevice.getDeviceIds()){
            InputDevice d=InputDevice.getDevice(id);
            if(d!=null&&!d.isVirtual()&&(d.supportsSource(InputDevice.SOURCE_GAMEPAD)||d.supportsSource(InputDevice.SOURCE_JOYSTICK)))return true;
        }
        return false;
    }
    int dp(float n){return Math.round(n*getResources().getDisplayMetrics().density);}
    LinearLayout box(boolean horizontal){
        LinearLayout b=new LinearLayout(this);b.setOrientation(horizontal?0:1);b.setGravity(Gravity.CENTER_VERTICAL);return b;
    }
    LinearLayout.LayoutParams lp(int width,int height,float weight){return new LinearLayout.LayoutParams(width,height,weight);}
    void pad(View v,int x,int y){v.setPadding(dp(x),dp(y),dp(x),dp(y));}
    GradientDrawable panel(int fill,int border,int radius){
        GradientDrawable d=new GradientDrawable(); d.setColor(fill);d.setCornerRadius(dp(radius));
        if(border!=0)d.setStroke(Math.max(1,dp(0.8f)),border);return d;
    }
    TextView text(String s,int size,int color,boolean bold){
        TextView t=new TextView(this); t.setText(s); t.setTextColor(color);t.setTextSize(size);
        t.setTypeface(Typeface.create(bold?"sans-serif-medium":"sans-serif",0));t.setGravity(Gravity.CENTER_VERTICAL);
        t.setIncludeFontPadding(false);return t;
    }
    TextView button(String title,boolean primary,View.OnClickListener click){
        TextView b=text(title,primary?16:14,primary?INK:ICE,true);
        StateListDrawable bg=new StateListDrawable();
        bg.addState(new int[]{android.R.attr.state_pressed},panel(primary?0xffd7aa6e:0xff375269,0,10));
        bg.addState(new int[]{android.R.attr.state_focused},panel(primary?0xffffde9f:0xff33485a,primary?Color.WHITE:GOLD,10));
        bg.addState(new int[0],panel(primary?GOLD:0xff1a2d3e,primary?0:LINE,10));
        b.setBackground(bg);b.setFocusable(true);b.setOnClickListener(click);b.setGravity(Gravity.CENTER);
        pad(b,9,10);b.setMinHeight(dp(44));return b;
    }
    void gap(LinearLayout b,int px){View v=new View(this);b.addView(v,dp(px),dp(px));}
    void flex(LinearLayout b){b.addView(new View(this),lp(0,0,1));}
    void notice(String s){Toast.makeText(this,s,Toast.LENGTH_LONG).show();}
    void confirm(String title,String msg,String label,Runnable ok){
        new AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert)
            .setTitle(title).setMessage(msg).setNegativeButton("Cancelar",null)
            .setPositiveButton(label,(d,n)->ok.run()).show();
    }
    final class Sky extends View {
        Sky(){super(MainActivity.this);}
        protected void onDraw(Canvas c){
            float w=getWidth(),h=getHeight(),x=.21f*w,y=.40f*h,r=Math.min(w*.208f,h*.54f);
            Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
            p.setShader(new RadialGradient(x,y,r*1.6f,new int[]{0xff24485b,0xff112739,0xff080f19},null,Shader.TileMode.CLAMP));
            c.drawRect(0,0,w,h,p);p.setShader(null);Random rng=new Random(8752);
            for(int i=0;i<220;i++){p.setColor(Color.argb(30+rng.nextInt(105),208,223,239));c.drawCircle(w*rng.nextFloat(),h*rng.nextFloat(),dp(.6f)*rng.nextFloat()+.55f,p);}
            c.translate(x,y);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(Math.max(1,dp(.55f)));
            p.setColor(0x48d4b57e);c.drawCircle(0,0,r*.92f,p);c.drawCircle(0,0,r*.955f,p);
            p.setColor(0x2757acc5);c.drawCircle(0,0,r*.72f,p);
            for(int i=0;i<120;i++){c.rotate(3);p.setColor(i%10==0?0x8afbe4b6:0x45759ba9);
                c.drawLine(0,-r*.922f,0,-r*(i%10==0?.86f:.904f),p);}
            for(int i=0;i<8;i++){c.rotate(45);p.setColor(0x279dd8e1);c.drawLine(0,-r*.86f,r*.52f,r*.52f,p);
                c.drawLine(0,-r*.86f,-r*.52f,r*.52f,p);}
        }
    }
    @Override public void onCreate(Bundle state){
        super.onCreate(state);
        prefs=getSharedPreferences("sop_cfg",0);saves=new SaveStore(getFilesDir());
        manager=(InputManager)getSystemService(INPUT_SERVICE);
        if(state!=null){tab=state.getInt("tab");game=state.getBoolean("game");String path=state.getString("export");if(path!=null)exporting=new File(saves.vault,path);}
        FrameLayout frame=new FrameLayout(this);frame.addView(new Sky());
        LinearLayout root=box(true);pad(root,22,14);frame.addView(root);setContentView(frame);
        LinearLayout hero=box(false);pad(hero,10,6);root.addView(hero,lp(0,-1,0.41f));
        controller=text("",12,TEAL,true);hero.addView(controller);flex(hero);
        boolean compact=getResources().getConfiguration().screenHeightDp<355;
        TextView title=text("Stranger of\nParadise",compact?31:39,ICE,false);
        title.setTypeface(Typeface.SERIF);title.setLineSpacing(0,.94f);title.setShadowLayer(10,0,3,0xff071426);
        hero.addView(title);gap(hero,7);
        TextView origin=text("FINAL FANTASY ORIGIN",12,GOLD,true);origin.setLetterSpacing(.15f);hero.addView(origin);
        flex(hero);
        play=button("▶   Jogar",true,v->play());hero.addView(play,lp(-1,-2,0));gap(hero,7);
        info=text("",12,DIM,false);info.setGravity(Gravity.CENTER);info.setMinLines(2);hero.addView(info,lp(-1,-2,0));
        gap(root,14);
        LinearLayout card=box(false);card.setBackground(panel(0xf5101e2b,LINE,17));pad(card,15,12);root.addView(card,lp(0,-1,.59f));
        LinearLayout bar=box(true);
        for(int i=0;i<2;i++){
            final int which=i;tabs[i]=button(i==0?"Partidas":"Ajustes",false,v->{if(!busy){tab=which;render();}});
            if(i>0)gap(bar,7);bar.addView(tabs[i],lp(0,-2,1));
        }
        card.addView(bar);gap(card,10); ScrollView scroll=new ScrollView(this);
        page=box(false);page.setGravity(Gravity.TOP);scroll.addView(page);card.addView(scroll,lp(-1,0,1));
        setPad();render();
        if(!game)task("Verificando saves…",()->{saves.recover();return "";},null);
    }
    public void onSaveInstanceState(Bundle b){
        super.onSaveInstanceState(b);b.putInt("tab",tab);b.putBoolean("game",game);
        if(exporting!=null)b.putString("export",exporting.getName());
    }
    public void onWindowFocusChanged(boolean has){
        super.onWindowFocusChanged(has);
        if(has)getWindow().getDecorView().setSystemUiVisibility(5894);
    }
    @Override protected void onStart(){super.onStart();manager.registerInputDeviceListener(this,null);setPad();}
    @Override protected void onStop(){manager.unregisterInputDeviceListener(this);super.onStop();}
    void setPad(){controller.setText(padPresent()?"●   Controle conectado":"◇   Controles na tela");}
    public void onInputDeviceAdded(int id){setPad();}
    public void onInputDeviceRemoved(int id){setPad();}
    public void onInputDeviceChanged(int id){setPad();}
    @Override public void onBackPressed(){if(busy)return;if(tab!=0){tab=0;render();}else super.onBackPressed();}
    private String missing(){
        for(String s:new String[]{"libbbaot.so","boot-linked.bin","content.bin","setpc-inline.bin"})if(!new File(getFilesDir(),s).isFile())return s;
        File ex=getExternalFilesDir(null);return ex!=null&&new File(ex,"app0").isDirectory()?null:"app0";
    }
    interface Job {String run() throws Exception;}
    void task(String label,Job work,Runnable next){
        if(busy||game)return;
        busy=true;info.setText(label);play.setEnabled(false);play.setAlpha(.6f);page.setVisibility(View.INVISIBLE);
        disk.execute(()->{
            String msg;boolean ok=false;List<File> updated=null;
            try{msg=work.run();updated=saves.list();ok=true;}
            catch(Exception e){android.util.Log.e("SopLauncher",label,e);msg="Operação interrompida. "+e.getMessage();}
            String result=msg;boolean success=ok;List<File> snap=updated;
            runOnUiThread(()->{
                if(isDestroyed()||isFinishing())return;
                if(snap!=null)entries=snap;
                busy=false;play.setEnabled(true);play.setAlpha(1);page.setVisibility(View.VISIBLE);
                render();
                if(!result.isEmpty())notice(result);
                if(success&&next!=null)next.run();
            });
        });
    }
    void play(){
        if(game||busy)return;
        String need=missing();
        if(need!=null){notice("Arquivo de jogo ausente: "+need);return;}
        task("Protegendo o progresso…",()->{
            saves.backup("auto");
            if(prefs.getBoolean("pt",true)){Language.install(this);LocationTitles.install(this);}
            return "";
        },()->{game=true;startActivityForResult(new Intent(this,GameActivity.class),PLAY);});
    }
    String human(File f){
        String k=SaveStore.kind(f);
        return (k.equals("auto")?"Automático":k.equals("antes")?"Antes da restauração":k.equals("importado")?"Importado":"Manual")
             +"  ·  "+new SimpleDateFormat("dd/MM/yy HH:mm",Locale.ROOT).format(new Date(SaveStore.date(f)));
    }
    void actions(File f){
        new AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert).setTitle(human(f))
            .setItems(new String[]{"Restaurar partida","Exportar ZIP","Excluir cópia"},(d,i)->{
                if(i==0)confirm("Restaurar esta partida?",human(f)+"\nO progresso atual será guardado em outra cópia.","Restaurar",
                    ()->task("Restaurando…",()->{saves.restore(f);return "Partida restaurada.";},null));
                if(i==1){exporting=f;startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("application/zip")
                    .addCategory(Intent.CATEGORY_OPENABLE).putExtra(Intent.EXTRA_TITLE,"SOP-"+SaveStore.date(f)+".zip"),EXPORT);}
                if(i==2)confirm("Excluir esta cópia?",human(f)+"\nA partida em uso será mantida.","Excluir",
                    ()->task("Excluindo…",()->{SaveStore.check(saves.list().contains(f)&&f.delete(),"Falha ao excluir");return "Cópia excluída.";},null));
            }).show();
    }
    @Override protected void onActivityResult(int req,int result,Intent data){
        super.onActivityResult(req,result,data);
        if(req==PLAY){
            game=false;
            if(result==RESTART)play();
            else task("Lendo as partidas…",()->{saves.recover();return "";},null);
            return;
        }
        if(result!=RESULT_OK||data==null||data.getData()==null)return;
        Uri uri=data.getData();
        if(req==IMPORT)task("Conferindo arquivo…",()->{
            try(InputStream in=getContentResolver().openInputStream(uri)){saves.importZip(in);}
            return "Backup importado. Selecione a cópia para restaurar.";
        },null);
        if(req==EXPORT&&exporting!=null){File f=exporting;exporting=null;
            task("Exportando…",()->{try(OutputStream out=getContentResolver().openOutputStream(uri,"wt")){saves.export(f,out);}return "Backup exportado.";},null);}
    }
    void describe(String text){TextView v=text(text,13,DIM,false);v.setLineSpacing(dp(2),1);page.addView(v);gap(page,10);}
    void label(String name){TextView t=text(name,13,GOLD,true);page.addView(t);gap(page,7);}
    void option(String name,String key,boolean def){
        Switch b=new Switch(this);b.setText(name);b.setTextSize(14);b.setTextColor(ICE);b.setMinHeight(dp(46));b.setSwitchPadding(dp(8));
        b.setShowText(false);
        int[][] states={{android.R.attr.state_checked},{}};
        b.setThumbTintList(new android.content.res.ColorStateList(states,new int[]{TEAL,0xffb4bfca}));
        b.setTrackTintList(new android.content.res.ColorStateList(states,new int[]{0xff317368,0xff495866}));
        b.setChecked(prefs.getBoolean(key,def));b.setOnCheckedChangeListener((v,checked)->{prefs.edit().putBoolean(key,checked).apply();summary();});
        page.addView(b,lp(-1,-2,0));
    }
    void summary(){
        info.setText(LABEL[index(prefs)]+"   ·   "+(prefs.getBoolean("pt",true)?"Português (BR)":"Idioma do jogo")+"\n"+
            (missing()==null?"Backup automático ativado":"Falta instalar "+missing()));
    }
    void render(){
        page.removeAllViews();summary();
        ((ScrollView)page.getParent()).scrollTo(0,0);
        for(int i=0;i<2;i++){tabs[i].setTextColor(i==tab?GOLD:DIM);tabs[i].setSelected(i==tab);
            tabs[i].setText(i==0?(tab==0?"◆  Partidas":"Partidas"):(tab==1?"◆  Ajustes":"Ajustes"));}
        if(tab==0){
            LinearLayout actions=box(true);
            actions.addView(button("Criar backup",false,v->task("Copiando a partida…",()->saves.backup("manual")==null?"Ainda não há progresso salvo.":"Cópia criada e verificada.",null)),lp(0,-2,1.2f));
            gap(actions,8);actions.addView(button("Importar ZIP",false,v->startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"),IMPORT)),lp(0,-2,1));
            page.addView(actions);gap(page,12);
            label(entries.isEmpty()?"Backup automático":"Cópias salvas  ·  "+entries.size());
            describe(entries.isEmpty()?"Antes de jogar, o app copia seu save. Você pode manter até 5 cópias automáticas e quantas manuais quiser.":"Toque na cópia para restaurar ou exportar.");
            for(File f:entries){
                TextView item=button(human(f)+"     ›",false,v->actions(f));item.setGravity(Gravity.CENTER_VERTICAL);item.setTextSize(13);
                page.addView(item,lp(-1,-2,0));gap(page,6);
            }
            describe("As cópias ficam no app. Exporte um ZIP antes de desinstalar.");
        }else{
            label("Resolução do jogo");
            LinearLayout q=box(true);
            for(int i=0;i<4;i++){final int pick=i;if(i>0)gap(q,5);
                TextView b=button(LABEL[i],index(prefs)==i,v->{prefs.edit().putInt("res_idx",pick).apply();render();});
                b.setTextSize(14);pad(b,1,7);q.addView(b,lp(0,-2,1));}
            page.addView(q);gap(page,8);
            describe("Durante a partida, use Voltar para trocar a resolução e reiniciar o jogo.");
            label("Sombreamento em 720p");
            LinearLayout shadeBox=box(true);
            String[] shadeNames={"Original","Equilibrado","Desempenho"};
            for(int i=0;i<shadeNames.length;i++){
                final int pick43=i;
                if(i>0)gap(shadeBox,4);
                TextView shade=button(shadeNames[i],prefs.getInt("castle43",0)==i,
                        v->{prefs.edit().putInt("castle43",pick43).apply();render();});
                shade.setTextSize(12);pad(shade,1,7);shadeBox.addView(shade,lp(0,-2,1));
            }
            page.addView(shadeBox);gap(page,8);
            describe("Experimental no S25. Equilibrado e Desempenho mantêm 1280 × 720 e reduzem o detalhe de alguns efeitos e superfícies. Se notar serrilhado, escolha Original. A mudança vale na próxima partida.");
            label("Limite durante o jogo");
            LinearLayout rateBox=box(true);
            for(int i=0;i<FrameMode.VALUES.length;i++){
                final int mode=FrameMode.VALUES[i];
                if(i>0)gap(rateBox,5);
                TextView b=button(FrameMode.LABELS[i],frameMode(prefs)==mode,
                        v->{prefs.edit().putInt("sop_frame_mode",mode).apply();render();});
                b.setTextSize(13);pad(b,1,7);rateBox.addView(b,lp(0,-2,1));
            }
            page.addView(rateBox);gap(page,8);
            describe("30 FPS é um teto. O modo 25 auto baixa para 20 com aquecimento. Os vídeos mantêm a velocidade original. Use Voltar para trocar durante a partida.");
            if(android.os.Build.VERSION.SDK_INT>=33){
                option("Apresentação direta em 720p","direct36",false);
                describe("Experimental. Evita uma cópia de tela no app. Se a imagem falhar, desative aqui.");
            }
            option("Textos em português (BR)","pt",true);
            option("Ocultar botões com controle físico","hide",true);
            option("Mostrar FPS","fps",true);
            option("Suavizar transições de sombra","shadows",true);
            describe("Reduz a faixa escura no piso do castelo. Desative para comparar com as sombras anteriores.");
            option("Recompilar shader da Ruptura de Alma","burst_rebuild",false);
            describe("Ative se a tela ficar branca após a finalização. O primeiro golpe pode ter uma pausa curta. O brilho do Antigravity permanece ativo.");
            option("Efeitos de áudio NGS2","fx",true);
            describe("Usa a distribuição de áudio do jogo, a reverberação, os filtros e as transições de volume.");
            option("Realçar efeitos curtos","short",true);
            describe("Realça em até 6 dB os sons mono de até um segundo que ficam baixos depois da distribuição entre os canais.");
            option("Mixagem estéreo ampliada","mix",true);
            describe("Inclui os canais de efeitos e graves na saída estéreo. Desative para comparar com a mixagem da FPS15.");
        }
    }
}
