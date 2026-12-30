package de.biggo.flxxx3;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.os.Build;
import android.util.Log;
import android.view.KeyEvent;

// Music player without a mixer: the volume of Android has only about 15 steps, and in the upper
// half one of them is a jump of 2 to 4 dB. While the app is in front its volume keys go in
// thirds of a step there: the system stays on its step, the app plays the rest quieter
// (EnginePregain, [ReplayGain],PlayerVolume). In the background the keys belong to the system.
//
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
final class FineVolume {
    private static final int PARTS = 3;

    private static boolean sOn = false;
    // Thirds below the step of the system (0: the app takes nothing away).
    private static int sPart = 0;
    // The step the thirds belong to.
    private static int sIndex = -1;
    private static BroadcastReceiver sWatch;

    private FineVolume() {
    }

    // Main thread. off: DJ mode or a controller is there; the keys are those of the system again.
    static void enable(boolean on) {
        sOn = on;
        final MainActivity activity = MainActivity.sInstance;
        if (on && sWatch == null && activity != null) {
            // The volume was changed elsewhere (background, quick settings, headphones) or
            // belongs to another output now: nothing is taken away any more.
            sWatch = new BroadcastReceiver() {
                @Override
                public void onReceive(Context context, Intent intent) {
                    AudioManager manager = context.getSystemService(AudioManager.class);
                    if (sPart > 0 && manager.getStreamVolume(AudioManager.STREAM_MUSIC) != sIndex) {
                        reset();
                    }
                }
            };
            IntentFilter filter = new IntentFilter("android.media.VOLUME_CHANGED_ACTION");
            filter.addAction("android.media.STREAM_DEVICES_CHANGED_ACTION");
            Context context = activity.getApplicationContext();
            if (Build.VERSION.SDK_INT >= 33) {
                context.registerReceiver(sWatch, filter, Context.RECEIVER_EXPORTED);
            } else {
                context.registerReceiver(sWatch, filter);
            }
        }
        if (!on) {
            reset();
        }
    }

    // Another output (headphones, Bluetooth): it has its own step.
    static void reset() {
        if (sPart != 0) {
            sPart = 0;
            PlayerService.send("volume\n0\n-1", 0);
        }
    }

    // true: done here, the system does not get the key.
    static boolean onKey(Context context, KeyEvent event) {
        final int key = event.getKeyCode();
        if (!sOn || (key != KeyEvent.KEYCODE_VOLUME_UP && key != KeyEvent.KEYCODE_VOLUME_DOWN)) {
            return false;
        }
        final AudioManager manager = context.getSystemService(AudioManager.class);
        // (A call, or a volume that cannot be changed: the keys mean something else.)
        if (manager.getMode() != AudioManager.MODE_NORMAL || manager.isVolumeFixed()) {
            return false;
        }
        if (event.getAction() != KeyEvent.ACTION_DOWN) {
            return true;
        }
        final int stream = AudioManager.STREAM_MUSIC;
        final int max = manager.getStreamMaxVolume(stream);
        final int now = manager.getStreamVolume(stream);
        if (now != sIndex) {
            sPart = 0;
        }
        int index = now;
        int part = sPart;
        if (key == KeyEvent.KEYCODE_VOLUME_UP) {
            if (part > 0) {
                --part;
            } else if (index < max) {
                ++index;
                part = parts(index, max) - 1;
            }
        } else if (index > 0) {
            if (part + 1 < parts(index, max)) {
                ++part;
            } else {
                --index;
                part = 0;
            }
        }
        if (index != now) {
            manager.setStreamVolume(stream, index, 0);
            if (manager.getStreamVolume(stream) != index) {
                // Not allowed (warning about loud headphones, do not disturb): the system asks.
                sPart = 0;
                sIndex = manager.getStreamVolume(stream);
                PlayerService.send("volume\n0\n-1", 0);
                manager.adjustStreamVolume(stream, index > now ? AudioManager.ADJUST_RAISE
                        : AudioManager.ADJUST_LOWER, AudioManager.FLAG_SHOW_UI);
                return true;
            }
        }
        sIndex = index;
        sPart = part;
        final double below = part * stepDb(manager, index) / PARTS;
        final double shown = max > 0 ? (index - (double) part / PARTS) / max : 0;
        PlayerService.send("volume\n" + below + "\n" + shown, 0);
        return true;
    }

    // Thirds in the upper half, whole steps below it (they are small there for the ear, and it
    // does not take forever to get quiet).
    private static int parts(int index, int max) {
        return index > max / 2 ? PARTS : 1;
    }

    // How much louder this step is than the one below it.
    private static double stepDb(AudioManager manager, int index) {
        try {
            int type = AudioDeviceInfo.TYPE_BUILTIN_SPEAKER;
            for (AudioDeviceInfo d : manager.getDevices(AudioManager.GET_DEVICES_OUTPUTS)) {
                final int t = d.getType();
                if (t == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP || t == AudioDeviceInfo.TYPE_WIRED_HEADPHONES
                        || t == AudioDeviceInfo.TYPE_WIRED_HEADSET || t == AudioDeviceInfo.TYPE_USB_HEADSET
                        || t == 26 /* TYPE_BLE_HEADSET, API 31 */) {
                    type = t;
                }
            }
            final double db = manager.getStreamVolumeDb(AudioManager.STREAM_MUSIC, index, type)
                    - manager.getStreamVolumeDb(AudioManager.STREAM_MUSIC, index - 1, type);
            if (db > 0.3 && db < 10) {
                return db;
            }
        } catch (Exception e) {
            Log.w("FLXXX3", "volume step not known: " + e);
        }
        return 3.0;
    }
}
