package org.pmcsrecomp.colorsplash;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.IBinder;
import android.os.RemoteException;
import android.os.ResultReceiver;

// A separate process keeps the task in front while the old SDL runtime exits.
public final class RestartActivity extends Activity {
    private IBinder runtime;
    private final IBinder.DeathRecipient stopped = () -> runOnUiThread(this::relaunch);

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        Bundle data = getIntent().getExtras();
        runtime = data.getBinder("runtime");
        if (runtime == null) { relaunch(); return; }
        try {
            runtime.linkToDeath(stopped, 0);
            ResultReceiver ready = data.getParcelable("ready", ResultReceiver.class);
            if (ready != null) ready.send(0, null);
        } catch (RemoteException alreadyStopped) {
            relaunch();
        }
    }

    private void relaunch() {
        if (isFinishing() || isDestroyed()) return;
        startActivity(new Intent(this, GameActivity.class)
                .putExtra("root", getIntent().getStringExtra("root"))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));
        finish();
    }
}
