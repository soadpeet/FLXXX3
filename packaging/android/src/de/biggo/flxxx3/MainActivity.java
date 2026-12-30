package de.biggo.flxxx3;

import android.app.ActivityOptions;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.hardware.display.DisplayManager;
import android.net.Uri;
import androidx.core.content.FileProvider;
import java.io.File;
import java.util.ArrayList;
import android.os.Build;
import android.os.Bundle;
import android.view.Display;
import android.view.KeyEvent;
import android.view.WindowInsets;
import android.view.WindowManager;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;
import org.qtproject.qt.android.QtActivityBase;

public class MainActivity extends QtActivityBase {
    // The running activity (also read by LauncherActivity: a running app is brought to the front).
    static MainActivity sInstance;

    // ADVANCED SETTINGS > INFO > SHARE LOG: offers the log files to other apps (mail,
    // messenger, cloud) with the Android share menu. The files lie in the app's folder on the
    // shared storage; the FileProvider of Qt (authority <package>.qtprovider) grants access.
    public static void shareFiles(final String[] paths, final String subject) {
        final MainActivity activity = sInstance;
        if (activity == null || paths == null || paths.length == 0) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    ArrayList<Uri> uris = new ArrayList<>();
                    String authority = activity.getPackageName() + ".qtprovider";
                    for (String path : paths) {
                        uris.add(FileProvider.getUriForFile(activity, authority, new File(path)));
                    }
                    Intent send = new Intent(uris.size() == 1 ? Intent.ACTION_SEND
                                                              : Intent.ACTION_SEND_MULTIPLE);
                    send.setType("text/plain");
                    send.putExtra(Intent.EXTRA_SUBJECT, subject);
                    if (uris.size() == 1) {
                        send.putExtra(Intent.EXTRA_STREAM, uris.get(0));
                    } else {
                        send.putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris);
                    }
                    send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    activity.startActivity(Intent.createChooser(send, subject));
                } catch (Exception e) {
                    android.util.Log.w("mixxx-qml", "share failed: " + e);
                }
            }
        });
    }

    // Starts the app again in a new process (called from native code when the controller was
    // plugged in after the start and the sound could not go to it).
    public static void restartApp() {
        final MainActivity activity = sInstance;
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                Intent mainIntent = activity.getPackageManager()
                        .getLaunchIntentForPackage(activity.getPackageName());
                if (mainIntent == null) {
                    return;
                }
                mainIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                Intent restart = new Intent(activity, RestartActivity.class);
                restart.putExtra(RestartActivity.EXTRA_MAIN_INTENT, mainIntent);
                restart.putExtra(RestartActivity.EXTRA_PID, android.os.Process.myPid());
                activity.startActivity(restart);
            }
        });
    }

    // ADVANCED SETTINGS > START > SCREEN: the monitor the app starts on, kept for the next
    // start (LauncherActivity reads it).
    public static void setStartMonitor(int index) {
        final MainActivity activity = sInstance;
        if (activity != null) {
            LauncherActivity.saveMonitor(activity, index);
        }
    }

    // The display the running app can move to: from the phone to the (first) external monitor and
    // back. null: there is none (or the app does not run).
    private static Display otherDisplay() {
        final MainActivity activity = sInstance;
        if (activity == null) {
            return null;
        }
        DisplayManager manager = (DisplayManager) activity.getSystemService(Context.DISPLAY_SERVICE);
        if (activity.getWindowManager().getDefaultDisplay().getDisplayId() != Display.DEFAULT_DISPLAY) {
            return manager.getDisplay(Display.DEFAULT_DISPLAY);
        }
        Display found = null;
        for (Display d : manager.getDisplays()) {
            if (d.getDisplayId() != Display.DEFAULT_DISPLAY
                    && (d.getFlags() & Display.FLAG_PRIVATE) == 0
                    && (found == null || d.getDisplayId() < found.getDisplayId())) {
                found = d;
            }
        }
        return found;
    }

    // "" = no other display, "device" = the app is on a monitor and can move to the phone,
    // "monitor" = the other way round.
    public static String otherScreen() {
        try {
            Display other = otherDisplay();
            return other == null ? "" : other.getDisplayId() == Display.DEFAULT_DISPLAY ? "device" : "monitor";
        } catch (Exception e) {
            return "";
        }
    }

    // Moves the running app to the other display. The activity must survive the change of the
    // configuration (configChanges in the manifest): when Android makes a new one, Qt restarts
    // the whole app (music and USB audio stop).
    public static void moveToOtherScreen() {
        final MainActivity activity = sInstance;
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Display other = otherDisplay();
                    if (other == null) {
                        return;
                    }
                    android.util.Log.i("mixxx-qml", "move to display " + other.getDisplayId());
                    Intent same = new Intent(activity, activity.getClass());
                    same.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
                    activity.startActivity(same, ActivityOptions.makeBasic()
                            .setLaunchDisplayId(other.getDisplayId()).toBundle());
                } catch (Exception e) {
                    android.util.Log.w("mixxx-qml", "move to the other display failed: " + e);
                }
            }
        });
    }

    // PLAYER mode: upright on the phone (DJ mode: landscape). Kept for the next start, so that
    // the app starts in the right orientation and does not turn after the start.
    static final String PREFS_PLAYER = "flxxx3_player";
    static final String KEY_PORTRAIT = "portrait";

    private static int orientationFor(boolean portrait) {
        return portrait ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT
                        : ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE;
    }

    public static void setPortrait(final boolean portrait) {
        final MainActivity activity = sInstance;
        if (activity == null) {
            return;
        }
        activity.getSharedPreferences(PREFS_PLAYER, MODE_PRIVATE)
                .edit().putBoolean(KEY_PORTRAIT, portrait).apply();
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                int wanted = orientationFor(portrait);
                if (activity.getRequestedOrientation() != wanted) {
                    activity.setRequestedOrientation(wanted);
                }
                activity.showNavigationBar(portrait);
            }
        });
    }

    // BACK at the top of the music player: the app goes to the background like other players
    // (the music keeps playing), it is not closed.
    public static void moveToBackground() {
        final MainActivity activity = sInstance;
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                activity.moveTaskToBack(true);
            }
        });
    }

    // The music player (upright) shows the Android keys (BACK, HOME, recent apps) and the status
    // bar at the top (time, battery); the DJ view hides them so that they are not touched by
    // accident. The app draws behind them either way
    // (edge to edge); the QML keeps its buttons clear of them (SafeArea).
    private void showNavigationBar(boolean show) {
        WindowInsetsControllerCompat controller =
                WindowCompat.getInsetsController(getWindow(), getWindow().getDecorView());
        if (show) {
            controller.setSystemBarsBehavior(WindowInsetsControllerCompat.BEHAVIOR_DEFAULT);
            controller.setAppearanceLightStatusBars(false); // light icons on the black app
            controller.setAppearanceLightNavigationBars(false);
            controller.show(WindowInsetsCompat.Type.navigationBars()
                    | WindowInsetsCompat.Type.statusBars());
        } else {
            controller.setSystemBarsBehavior(
                    WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            controller.hide(WindowInsetsCompat.Type.navigationBars()
                    | WindowInsetsCompat.Type.statusBars());
        }
    }

    // Called from native code: finer steps for the volume keys (music player without a mixer).
    public static void setFineVolume(final boolean on) {
        final MainActivity activity = sInstance;
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                FineVolume.enable(on);
            }
        });
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        return FineVolume.onKey(this, event) || super.dispatchKeyEvent(event);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        // Qt hides the system bars again now and then (e.g. when the window gets the focus).
        if (hasFocus && getSharedPreferences(PREFS_PLAYER, MODE_PRIVATE).getBoolean(KEY_PORTRAIT, false)) {
            showNavigationBar(true);
        }
    }

    @Override
    public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        sInstance = this;
        setRequestedOrientation(orientationFor(
                getSharedPreferences(PREFS_PLAYER, MODE_PRIVATE).getBoolean(KEY_PORTRAIT, false)));

        // Disable drawing over cutout - isn't working
        WindowManager.LayoutParams lp = this.getWindow().getAttributes();
        lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_NEVER;
        // Set here, before anything is drawn (before, the QML set them when its main window was
        // ready, about 6 s after the start: every change of the window attributes laid out the
        // window again while Qt was drawing, which crashed the app in the system graphics
        // (libgui / RenderThread), mostly at the first start after an installation):
        // the screen stays on while the app is in front, and a fixed refresh rate (the adaptive
        // refresh of some phones makes a still picture flicker when the rate changes).
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        lp.preferredRefreshRate = 60.0f;
        getWindow().setAttributes(lp);
        final boolean player = getSharedPreferences(PREFS_PLAYER, MODE_PRIVATE).getBoolean(KEY_PORTRAIT, false);
        // IMMERSIVE_STICKY | HIDE_NAVIGATION | FULLSCREEN | LAYOUT_*; the music player without
        // HIDE_NAVIGATION and FULLSCREEN (the Android keys and the status bar stay).
        getWindow().getDecorView().setSystemUiVisibility(player ? 0x1700 : 0x1706);
        // Black behind the system bars and the camera cutout (it was the dark grey of the theme).
        getWindow().setBackgroundDrawable(new ColorDrawable(Color.BLACK));

        // DJ view: no system and navigation bar, to prevent accidental back or app switch.
        showNavigationBar(player);

        // Qt makes the window full screen a few seconds after the start and hides the system
        // overlays then (QtDisplayManager.setSystemUiVisibility). That changed the insets once
        // more while Qt was already drawing: the relayout of the surface at that moment crashed
        // the app now and then in the system graphics (libgui, release callback of the buffer
        // queue), mostly at the first start after an installation. Hiding them here already makes
        // Qt's later call a no-op, so the surface is not laid out again.
        if (Build.VERSION.SDK_INT >= 34) {
            getWindow().getInsetsController().hide(WindowInsets.Type.systemOverlays());
        }
    }
}
