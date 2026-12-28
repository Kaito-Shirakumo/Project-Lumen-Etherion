package org.pmcsrecomp.colorsplash;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.util.Xml;
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.*;
import java.io.*;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.concurrent.*;
import org.xmlpull.v1.XmlPullParser;

public final class SetupActivity extends Activity {
    private static final String RPX = "6c6369eaf984994ac64cde79b4244a4622bab5dc153e0e07a4fe5f5d60d7f7b2";
    private static final ExecutorService IMPORT = Executors.newSingleThreadExecutor();
    private static volatile boolean running;
    private static volatile long copied;
    private static volatile String error;
    private File game;
    private TextView status;
    private Button pick;
    private boolean resumed;
    private int dp(int value) { return Math.round(value*getResources().getDisplayMetrics().density); }
    private TextView label(LinearLayout layout, String text, int size) {
        TextView view=new TextView(this);
        view.setText(text); view.setTextSize(size); view.setTextColor(Color.WHITE);
        view.setGravity(Gravity.CENTER); view.setPadding(0,dp(9),0,dp(9));
        layout.addView(view); return view;
    }
    private boolean ready() {
        return new File(game,".pmcs-"+RPX).isFile() && new File(game,"code/main.rpx").isFile()
            && new File(game,"meta/meta.xml").isFile() && new File(game,"content").isDirectory();
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        android.content.SharedPreferences prefs=getSharedPreferences("storage",MODE_PRIVATE);
        if (!android.os.Environment.isExternalStorageManager() && !prefs.getBoolean("asked",false)) {
            prefs.edit().putBoolean("asked",true).apply();
            try {
                startActivityForResult(new Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        android.net.Uri.parse("package:"+getPackageName())),42);
                return;
            } catch (android.content.ActivityNotFoundException | SecurityException ignored) {}
        }
        initStorage();
    }
    private void initStorage() {
        // SCI reads language.txt through coreinit FS, which needs a real
        // directory even when the game was imported by an older APK.
        try (InputStream in=getAssets().open("sci/language.txt")) {
            Path sci=getFilesDir().toPath().resolve("sci");
            Files.createDirectories(sci);
            Path tmp=Files.createTempFile(sci,"language-",".tmp");
            try {
                Files.copy(in,tmp,StandardCopyOption.REPLACE_EXISTING);
                Files.move(tmp,sci.resolve("language.txt"),StandardCopyOption.ATOMIC_MOVE,
                           StandardCopyOption.REPLACE_EXISTING);
            } finally { Files.deleteIfExists(tmp); }
        } catch (IOException ex) {
            Toast.makeText(this,getString(R.string.failed,ex.toString()),Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        File base=null;
        if(android.os.Environment.isExternalStorageManager()) {
            File visible=new File(android.os.Environment.getExternalStorageDirectory(),"Paper Mario Color Splash Recompiled");
            if ((visible.mkdirs() || visible.isDirectory()) && visible.canWrite()) base=visible;
        }
        if(base==null) base=getExternalFilesDir(null);
        if(base==null) base=getFilesDir();
        for(String sub:new String[]{"save","states"}) new File(base,sub).mkdirs();
        game=new File(base,"game");
        game.mkdirs();
        if (ready()) { play(); return; }
        ScrollView scroll=new ScrollView(this);
        scroll.setFillViewport(true); scroll.setBackgroundColor(0xff10283c);
        LinearLayout layout=new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL); layout.setGravity(Gravity.CENTER);
        layout.setPadding(dp(28),dp(32),dp(28),dp(32));
        ImageView icon=new ImageView(this); icon.setImageResource(R.drawable.pmcs_icon);
        layout.addView(icon,dp(92),dp(92));
        label(layout,getString(R.string.app_name),23);
        TextView note=label(layout,getString(R.string.controller_note),17);
        note.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        note.setTextColor(0xffffdf80);
        note.setBackgroundColor(0xff203e55);
        note.setPadding(dp(12),dp(12),dp(12),dp(12));
        status=label(layout,getString(R.string.intro),16);
        label(layout,game.getAbsolutePath(),13);
        pick=new Button(this); pick.setText(R.string.choose);
        pick.setOnClickListener(v -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION),1));
        layout.addView(pick); scroll.addView(layout); setContentView(scroll);
    }
    private void play() {
        startActivity(new Intent(this,GameActivity.class).putExtra("root",game.getParent())); finish();
    }
    private final Runnable refresh=new Runnable() {
        @Override public void run() {
            if (!resumed || isFinishing()) return;
            if (ready()) { play(); return; }
            pick.setEnabled(!running);
            if (running) {
                getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                status.setText(copied==0 ? getString(R.string.checking) : getString(R.string.copying,copied>>20));
                status.postDelayed(this,350);
            } else {
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                status.setText(error==null ? getString(R.string.intro) : getString(R.string.failed,error));
            }
        }
    };
    @Override protected void onResume() { super.onResume(); resumed=true; if(status!=null) refresh.run(); }
    @Override protected void onPause() {
        resumed=false; if(status!=null) status.removeCallbacks(refresh); super.onPause();
    }
    @Override protected void onActivityResult(int request,int result,Intent intent) {
        super.onActivityResult(request,result,intent);
        if(request==42) { if(game==null) initStorage(); return; }
        if(request!=1 || result!=RESULT_OK || intent==null || intent.getData()==null || running) return;
        final Uri tree=intent.getData();
        running=true; copied=0; error=null;
        IMPORT.execute(() -> {
            try { install(tree); }
            catch(Exception e) { error=e.getMessage()==null ? e.toString() : e.getMessage(); }
            finally { running=false; }
        });
    }

    private static class Entry {
        String id; boolean folder; long length;
        Entry(Cursor c) {
            id=c.getString(0); folder=Document.MIME_TYPE_DIR.equals(c.getString(2));
            length=c.isNull(3) ? -1 : c.getLong(3);
        }
    }
    private Map<String,Entry> children(Uri tree,String id) throws IOException {
        Map<String,Entry> entries=new LinkedHashMap<>();
        Uri uri=DocumentsContract.buildChildDocumentsUriUsingTree(tree,id);
        String[] fields={Document.COLUMN_DOCUMENT_ID,Document.COLUMN_DISPLAY_NAME,Document.COLUMN_MIME_TYPE,Document.COLUMN_SIZE};
        try(Cursor c=getContentResolver().query(uri,fields,null,null,null)) {
            if(c==null) throw new IOException("Cannot read the selected folder.");
            while(c.moveToNext()) {
                String n=c.getString(1);
                if(n==null || n.isEmpty() || n.equals(".") || n.equals("..") || n.contains("/") || n.contains("\\")
                        || entries.put(n,new Entry(c))!=null) throw new IOException("Invalid or duplicate file name.");
            }
        }
        return entries;
    }
    private static void remove(File dir) throws IOException {
        File[] children=dir.listFiles();
        if(children!=null) for(File child:children) remove(child);
        Files.deleteIfExists(dir.toPath());
    }
    private void copy(Uri tree,Entry entry,File dest,byte[] buf,int depth) throws Exception {
        if(depth>64) throw new IOException("Folder nesting too deep.");
        if(entry.folder) {
            Files.createDirectory(dest.toPath());
            for(Map.Entry<String,Entry> child:children(tree,entry.id).entrySet())
                copy(tree,child.getValue(),new File(dest,child.getKey()),buf,depth+1);
            return;
        }
        Uri doc=DocumentsContract.buildDocumentUriUsingTree(tree,entry.id);
        try(InputStream in=getContentResolver().openInputStream(doc);
            OutputStream out=Files.newOutputStream(dest.toPath(),StandardOpenOption.CREATE_NEW)) {
            if(in==null) throw new IOException("Cannot read "+dest.getName());
            int n; long total=0;
            while((n=in.read(buf))!=-1) { out.write(buf,0,n); total+=n; copied+=n; }
            if(entry.length>=0 && total!=entry.length) throw new IOException("Incomplete file "+dest.getName());
        }
    }
    private void install(Uri tree) throws Exception {
        if(ready()) return;
        String[] existing=game.list();
        if(existing!=null && existing.length>0)
            throw new IOException("The game directory already contains files. Move them before importing.");
        Map<String,Entry> root=children(tree,DocumentsContract.getTreeDocumentId(tree));
        String[] parts={"code","meta","content"};
        for(String name:parts) if(!root.containsKey(name) || !root.get(name).folder)
            throw new IOException("Choose the folder containing code, content and meta.");
        File stage=Files.createTempDirectory(game.getParentFile().toPath(),"game.part-").toFile();
        byte[] buf=new byte[262144];
        try {
            copy(tree,root.get("code"),new File(stage,"code"),buf,0);
            MessageDigest hash=MessageDigest.getInstance("SHA-256");
            try(InputStream in=new FileInputStream(new File(stage,"code/main.rpx"))) {
                int n; while((n=in.read(buf))!=-1) hash.update(buf,0,n);
            }
            StringBuilder hex=new StringBuilder();
            for(byte b:hash.digest()) hex.append(String.format(Locale.ROOT,"%02x",b&255));
            if(!RPX.contentEquals(hex)) throw new IOException("This main.rpx does not match CNFP01.");
            copy(tree,root.get("meta"),new File(stage,"meta"),buf,0);
            String title=null;
            try(InputStream in=new FileInputStream(new File(stage,"meta/meta.xml"))) {
                XmlPullParser parser=Xml.newPullParser(); parser.setInput(in,null);
                while(parser.next()!=XmlPullParser.END_DOCUMENT)
                    if(parser.getEventType()==XmlPullParser.START_TAG && "title_id".equals(parser.getName()))
                        title=parser.nextText().trim().replace("-","").toUpperCase(Locale.ROOT);
            }
            if(!Arrays.asList("000500001F600B00","00050000101F6000","00050000101F5F00").contains(title))
                throw new IOException("Wrong title ID in meta.xml.");
            File content=new File(stage,"content");
            copy(tree,root.get("content"),content,buf,0);
            if(content.list()==null || content.list().length==0) throw new IOException("Empty content folder.");
            Files.createFile(new File(stage,".pmcs-"+RPX).toPath());
            if(game.exists() && (!game.isDirectory() || !game.delete()))
                throw new IOException("The game directory already contains files. Move them before importing.");
            Files.move(stage.toPath(),game.toPath(),StandardCopyOption.ATOMIC_MOVE);
        } finally { if(stage.exists()) remove(stage); }
    }
}
