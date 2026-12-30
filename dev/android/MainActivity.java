package com.profdrluigi.highseastrader;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.*;
import android.net.Uri;
import android.os.Bundle;
import android.text.InputType;
import android.view.*;
import android.view.inputmethod.*;
import android.widget.*;
import java.io.*;
import java.security.MessageDigest;
import java.util.Locale;

public final class MainActivity extends Activity {
    static { System.loadLibrary("hst"); }
    private static native boolean ready(String home);
    private static native void importIso(String path,String home);
    private static native void start(String home);
    private static native void stop();
    private static native void key(int code);
    private static native void pointer(int x,int y,int buttons);
    private static native int render(int[] buffer);
    private String home;
    private GameView view;
    private boolean running;
    private TextView status;
    private Button select;
    private static final String HASH="3d779c1a72c76b0bd5b0fa7e7e40d666304e6923270995e0e918ef4f37b7c2ea";

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        home=getFilesDir().getAbsolutePath();
        if(ready(home)){play();return;}
        LinearLayout page=new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER);
        page.setBackgroundColor(0xff092c38);
        TextView title=new TextView(this);
        title.setText("High Seas Trader");
        title.setGravity(Gravity.CENTER);
        title.setTypeface(Typeface.SERIF,Typeface.BOLD);
        title.setTextColor(0xffffebba);
        title.setTextSize(34);
        page.addView(title);
        status=new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setTextSize(16);
        status.setGravity(Gravity.CENTER);
        status.setPadding(16,12,16,24);
        status.setText("DOS 1.1\nWrapper 1.0.0\n\nSelect your English HST.ISO to install the game.");
        page.addView(status);
        select=new Button(this);
        select.setText("Choose HST.ISO");
        select.setMinWidth((int)(220*getResources().getDisplayMetrics().density));
        select.setOnClickListener(v->{
            Intent intent=new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent,1);
        });
        page.addView(select,new LinearLayout.LayoutParams(-2,-2));
        setContentView(page);
    }
    @Override protected void onActivityResult(int request,int result,Intent data) {
        super.onActivityResult(request,result,data);
        if(request!=1||result!=RESULT_OK||data==null)return;
        select.setEnabled(false);
        status.setText("Installing High Seas Trader…");
        Uri uri=data.getData();
        new Thread(()->{
            File temp=new File(getFilesDir(),"disc.tmp");
            try {
                MessageDigest digest=MessageDigest.getInstance("SHA-256");
                try(InputStream input=getContentResolver().openInputStream(uri);
                    OutputStream output=new FileOutputStream(temp)) {
                    byte[] buf=new byte[512*1024];
                    int n,total=0;
                    while((n=input.read(buf))!=-1) {
                        total+=n;
                        if(total>176996352)throw new IOException("Wrong ISO file");
                        digest.update(buf,0,n);
                        output.write(buf,0,n);
                    }
                }
                StringBuilder hash=new StringBuilder();
                for(byte b:digest.digest())hash.append(String.format(Locale.ROOT,"%02x",b&255));
                if(!HASH.contentEquals(hash))throw new IOException("Select the English High Seas Trader 1.1 HST.ISO.");
                importIso(temp.getAbsolutePath(),home);
                runOnUiThread(()->{if(!isDestroyed())play();});
            }catch(Exception e){
                runOnUiThread(()->{status.setText(e.getMessage());select.setEnabled(true);});
            }finally{temp.delete();}
        },"Disc import").start();
    }
    private void play() {
        try{start(home);}catch(RuntimeException e){error(e);return;}
        view=new GameView();
        setContentView(view);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().setDecorFitsSystemWindows(false);
        WindowInsetsController controls=getWindow().getInsetsController();
        if(controls!=null){
            controls.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            controls.hide(WindowInsets.Type.systemBars());
        }
        view.requestFocus();
    }
    private void error(Exception e) {
        running=false;
        new AlertDialog.Builder(this).setTitle("High Seas Trader").setMessage(e.getMessage())
            .setPositiveButton("Close",(d,n)->finish()).show();
    }
    @Override protected void onResume(){super.onResume();running=true;if(view!=null)view.postInvalidateOnAnimation();}
    @Override protected void onPause(){running=false;super.onPause();}
    @Override protected void onDestroy(){if(view!=null)stop();super.onDestroy();}
    @Override public void onBackPressed(){if(view==null)super.onBackPressed();else key(27);}

    final class GameView extends View {
        final Bitmap picture=Bitmap.createBitmap(320,200,Bitmap.Config.ARGB_8888);
        final int[] pixels=new int[320*200];
        final Rect bounds=new Rect();
        final InputMethodManager keyboard=getSystemService(InputMethodManager.class);
        boolean typing;
        int button=0;
        GameView(){
            super(MainActivity.this);
            setFocusableInTouchMode(true);
            setBackgroundColor(Color.BLACK);
            setPointerIcon(PointerIcon.getSystemIcon(getContext(),PointerIcon.TYPE_NULL));
        }
        @Override protected void onSizeChanged(int w,int h,int oldW,int oldH){
            int width=Math.min(w,h*4/3),height=width*3/4;
            int x=(w-width)/2,y=(h-height)/2;
            bounds.set(x,y,x+width,y+height);
        }
        @Override protected void onDraw(Canvas canvas){
            if(!running)return;
            try{
                int mode=render(pixels);
                if(mode<0){finish();return;}
                picture.setPixels(pixels,0,320,0,0,320,200);
                canvas.drawBitmap(picture,null,bounds,null);
                if(typing!=(mode==1)){
                    typing=mode==1;
                    if(typing)keyboard.showSoftInput(this,InputMethodManager.SHOW_IMPLICIT);
                    else keyboard.hideSoftInputFromWindow(getWindowToken(),0);
                }
                postInvalidateOnAnimation();
            }catch(RuntimeException e){error(e);}
        }
        private void point(MotionEvent event,int mask){
            if(bounds.isEmpty())return;
            pointer((int)((event.getX()-bounds.left)*320/bounds.width()),
                (int)((event.getY()-bounds.top)*200/bounds.height()),mask);
        }
        @Override public boolean onHoverEvent(MotionEvent event){point(event,0);return true;}
        @Override public boolean onTouchEvent(MotionEvent event){
            switch(event.getActionMasked()){
                case MotionEvent.ACTION_DOWN:
                    button=(event.getButtonState()&MotionEvent.BUTTON_SECONDARY)!=0?2:1;
                    point(event,button);
                    if(typing)keyboard.showSoftInput(this,InputMethodManager.SHOW_IMPLICIT);
                    break;
                case MotionEvent.ACTION_POINTER_DOWN:
                    button=2;point(event,button);break;
                case MotionEvent.ACTION_MOVE:point(event,button);break;
                case MotionEvent.ACTION_UP:case MotionEvent.ACTION_CANCEL:
                    button=0;point(event,button);performClick();break;
            }
            return true;
        }
        @Override public boolean performClick(){super.performClick();return true;}
        @Override public boolean onKeyDown(int code,KeyEvent e){
            int ascii=e.getUnicodeChar();
            if(code==KeyEvent.KEYCODE_DEL)ascii=8;
            if(code==KeyEvent.KEYCODE_ENTER)ascii=13;
            if(code==KeyEvent.KEYCODE_ESCAPE)ascii=27;
            if(ascii!=0){key(ascii);return true;}
            return super.onKeyDown(code,e);
        }
        @Override public boolean onCheckIsTextEditor(){return true;}
        @Override public InputConnection onCreateInputConnection(EditorInfo info){
            info.inputType=InputType.TYPE_CLASS_TEXT|InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            info.imeOptions=EditorInfo.IME_ACTION_DONE|EditorInfo.IME_FLAG_NO_EXTRACT_UI;
            return new BaseInputConnection(this,false){
                @Override public boolean commitText(CharSequence text,int cursor){
                    for(int i=0;i<text.length();i++)key(text.charAt(i)=='\n'?13:text.charAt(i));
                    return true;
                }
                @Override public boolean deleteSurroundingText(int before,int after){
                    for(int i=0;i<before;i++)key(8);
                    return true;
                }
                @Override public boolean performEditorAction(int action){key(13);return true;}
            };
        }
    }
}
