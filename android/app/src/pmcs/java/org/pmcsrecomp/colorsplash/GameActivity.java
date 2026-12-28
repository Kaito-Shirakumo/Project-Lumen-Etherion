package org.pmcsrecomp.colorsplash;

import android.os.Bundle;
import android.view.MotionEvent;
import android.view.PointerIcon;
import org.libsdl.app.SDLActivity;
import java.io.File;

public final class GameActivity extends SDLActivity {
    private static native boolean nativePanel(int action,int id,float x,float y);
    private final int[] origin=new int[2];
    private int finger=-1;

    @Override protected String[] getLibraries() { return new String[]{"SDL3","pmcs_recompiled"}; }
    @Override protected String[] getArguments() {
        File root=new File(getIntent().getStringExtra("root"));
        return new String[]{"--game",new File(root,"game").getPath(),"--save",new File(root,"save").getPath(),
                            "--user-dir",root.getPath()};
    }
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        if(mBrokenLibraries || mLayout==null) return;
        // Gamepad input can leave the touchscreen idle during play.
        mLayout.setKeepScreenOn(true);
        mLayout.setPointerIcon(PointerIcon.getSystemIcon(this,PointerIcon.TYPE_NULL));
    }

    // One finger owns the VPAD stylus until release. SDL keeps controller
    // events and handles touch gestures that start in the settings menu.
    @Override public boolean dispatchTouchEvent(MotionEvent e) {
        if (mBrokenLibraries || mSurface==null) return super.dispatchTouchEvent(e);
        int action=e.getActionMasked();
        if (action==MotionEvent.ACTION_DOWN) {
            cancelPanel();
            if (e.getToolType(0)!=MotionEvent.TOOL_TYPE_FINGER ||
                    mSurface.getWidth()==0 || mSurface.getHeight()==0)
                return super.dispatchTouchEvent(e);
            mSurface.getLocationInWindow(origin);
            int id=e.getPointerId(0);
            if (nativePanel(0,id,(e.getX()-origin[0])/mSurface.getWidth(),
                                 (e.getY()-origin[1])/mSurface.getHeight())) finger=id;
        }
        if (finger<0) return super.dispatchTouchEvent(e);
        if (action==MotionEvent.ACTION_CANCEL) cancelPanel();
        else if (action==MotionEvent.ACTION_UP || action==MotionEvent.ACTION_POINTER_UP) {
            if (e.getPointerId(e.getActionIndex())==finger) {
                nativePanel(2,finger,0,0);
                finger=-1;
            }
        } else if (action==MotionEvent.ACTION_MOVE) {
            int i=e.findPointerIndex(finger);
            if (i<0 || mSurface.getWidth()==0 || mSurface.getHeight()==0) cancelPanel();
            else nativePanel(1,finger,(e.getX(i)-origin[0])/mSurface.getWidth(),
                                      (e.getY(i)-origin[1])/mSurface.getHeight());
        }
        return true;
    }

    // Called on the SDL thread after save and renderer shutdown. Keep this
    // process alive until the restart activity can observe its termination.
    public boolean restartGame() {
        java.util.concurrent.CountDownLatch ready = new java.util.concurrent.CountDownLatch(1);
        Bundle data = new Bundle();
        data.putString("root", getIntent().getStringExtra("root"));
        data.putBinder("runtime", new android.os.Binder());
        data.putParcelable("ready", new android.os.ResultReceiver(null) {
            @Override protected void onReceiveResult(int code, Bundle result) { ready.countDown(); }
        });
        startActivity(new android.content.Intent(this, RestartActivity.class).putExtras(data));
        try {
            ready.await(3, java.util.concurrent.TimeUnit.SECONDS);
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
        }
        return true;
    }

    private void cancelPanel() {
        if (finger>=0) nativePanel(3,finger,0,0);
        finger=-1;
    }

    @Override protected void onPause() {
        cancelPanel();
        super.onPause();
    }
}
