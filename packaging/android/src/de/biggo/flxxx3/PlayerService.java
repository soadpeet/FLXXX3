// AI disclaimer: this file was written autonomously by an AI agent (Claude).
package de.biggo.flxxx3;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Build;
import android.os.IBinder;
import android.os.SystemClock;

// PLAYER mode: the music player as a media app of the system. While it is on, a small note
// sits in the status bar and the pulled down notifications show a small player (title, artist,
// position, previous / play-pause / next), also on the lock screen. Being a foreground service
// "media playback" also keeps the app alive in the background (BACK / HOME), so the music does
// not stop when the system tidies up.
//
// The QML player calls update() (track, position, playing) and stop() (DJ view, quit); the
// buttons of the system player come back through mediaCommand() to the QML player.
public class PlayerService extends Service {
    private static final String CHANNEL = "flxxx3_player";
    private static final int NOTIFICATION_ID = 4711;
    private static final String ACTION_PREV = "de.biggo.flxxx3.PREV";
    private static final String ACTION_TOGGLE = "de.biggo.flxxx3.TOGGLE";
    private static final String ACTION_NEXT = "de.biggo.flxxx3.NEXT";
    private static final String ACTION_DISMISS = "de.biggo.flxxx3.DISMISS";

    // The buttons of the system player: "play", "pause", "toggle", "next", "previous", "seek"
    // (value = position in ms), "stop".
    private static native void mediaCommand(String command, long value);

    private static PlayerService sInstance;
    private static MediaSession sSession;
    private static String sTitle = "";
    private static String sArtist = "";
    private static long sDurationMs = 0;
    private static long sPositionMs = 0;
    private static boolean sPlaying = false;
    // The small player was swiped away: it stays away until music is started again.
    private static boolean sDismissed = false;
    private static boolean sDismissPaused = false; // the pause that goes with it has arrived
    private static long sDismissTime = 0;

    public static void update(final String title, final String artist, final long durationMs,
            final long positionMs, final boolean playing) {
        final MainActivity activity = MainActivity.sInstance;
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (sDismissed) {
                    if (!playing) {
                        sDismissPaused = true;
                        return;
                    }
                    // Still the state from before the swipe, the pause is on its way.
                    if (!sDismissPaused && SystemClock.elapsedRealtime() - sDismissTime < 1500) {
                        return;
                    }
                    sDismissed = false;
                }
                sTitle = title != null ? title : "";
                sArtist = artist != null ? artist : "";
                sDurationMs = durationMs;
                sPositionMs = positionMs;
                sPlaying = playing;
                Context context = activity.getApplicationContext();
                ensureSession(context);
                updateSession();
                if (sInstance != null) {
                    sInstance.showNotification();
                } else {
                    try {
                        Intent intent = new Intent(context, PlayerService.class);
                        if (Build.VERSION.SDK_INT >= 26) {
                            context.startForegroundService(intent);
                        } else {
                            context.startService(intent);
                        }
                    } catch (Exception e) {
                        // Not allowed from the background (Android 12+): next time in front.
                    }
                }
            }
        });
    }

    public static void stop() {
        final MainActivity activity = MainActivity.sInstance;
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                sDismissed = false;
                close();
            }
        });
    }

    private static void close() {
        if (sInstance != null) {
            sInstance.stopForeground(true);
            sInstance.stopSelf();
        }
        if (sSession != null) {
            sSession.setActive(false);
            sSession.release();
            sSession = null;
        }
    }

    private static void ensureSession(Context context) {
        if (sSession != null) {
            return;
        }
        sSession = new MediaSession(context, "FLXXX3");
        sSession.setCallback(new MediaSession.Callback() {
            @Override
            public void onPlay() {
                send("play", 0);
            }

            @Override
            public void onPause() {
                send("pause", 0);
            }

            @Override
            public void onSkipToNext() {
                send("next", 0);
            }

            @Override
            public void onSkipToPrevious() {
                send("previous", 0);
            }

            @Override
            public void onSeekTo(long pos) {
                send("seek", pos);
            }

            @Override
            public void onStop() {
                send("pause", 0);
            }
        });
        // Tapping the small player opens the app.
        sSession.setSessionActivity(openAppIntent(context));
        sSession.setActive(true);
    }

    private static void send(String command, long value) {
        try {
            mediaCommand(command, value);
        } catch (UnsatisfiedLinkError e) {
            // The native side is not there (yet).
        }
    }

    private static void updateSession() {
        if (sSession == null) {
            return;
        }
        sSession.setMetadata(new MediaMetadata.Builder()
                .putString(MediaMetadata.METADATA_KEY_TITLE, sTitle)
                .putString(MediaMetadata.METADATA_KEY_ARTIST, sArtist)
                .putLong(MediaMetadata.METADATA_KEY_DURATION, sDurationMs)
                .build());
        sSession.setPlaybackState(new PlaybackState.Builder()
                .setActions(PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE
                        | PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_SKIP_TO_NEXT
                        | PlaybackState.ACTION_SKIP_TO_PREVIOUS | PlaybackState.ACTION_SEEK_TO
                        | PlaybackState.ACTION_STOP)
                .setState(sPlaying ? PlaybackState.STATE_PLAYING : PlaybackState.STATE_PAUSED,
                        sPositionMs, sPlaying ? 1.0f : 0.0f, SystemClock.elapsedRealtime())
                .build());
    }

    private static PendingIntent openAppIntent(Context context) {
        // The app's task comes to the front as it is (like the icon on the home screen).
        Intent intent = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
        if (intent == null) {
            intent = new Intent(context, MainActivity.class);
        }
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
        intent.setPackage(null);
        return PendingIntent.getActivity(context, 0, intent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
    }

    private PendingIntent actionIntent(String action, int request) {
        Intent intent = new Intent(this, PlayerService.class).setAction(action);
        return PendingIntent.getService(this, request, intent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
    }

    private Notification buildNotification() {
        NotificationManager manager = getSystemService(NotificationManager.class);
        if (Build.VERSION.SDK_INT >= 26 && manager.getNotificationChannel(CHANNEL) == null) {
            NotificationChannel channel = new NotificationChannel(CHANNEL, "Player",
                    NotificationManager.IMPORTANCE_LOW);
            channel.setShowBadge(false);
            manager.createNotificationChannel(channel);
        }
        Notification.Builder builder = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL)
                : new Notification.Builder(this);
        builder.setSmallIcon(R.drawable.ic_notify_player)
                .setContentTitle(sTitle)
                .setContentText(sArtist)
                .setContentIntent(openAppIntent(this))
                .setDeleteIntent(actionIntent(ACTION_DISMISS, 4))
                .setVisibility(Notification.VISIBILITY_PUBLIC)
                .setOnlyAlertOnce(true)
                .setShowWhen(false)
                .setOngoing(sPlaying)
                .addAction(new Notification.Action.Builder(
                        android.R.drawable.ic_media_previous, "Previous",
                        actionIntent(ACTION_PREV, 1)).build())
                .addAction(new Notification.Action.Builder(
                        sPlaying ? android.R.drawable.ic_media_pause
                                 : android.R.drawable.ic_media_play,
                        sPlaying ? "Pause" : "Play", actionIntent(ACTION_TOGGLE, 2)).build())
                .addAction(new Notification.Action.Builder(
                        android.R.drawable.ic_media_next, "Next",
                        actionIntent(ACTION_NEXT, 3)).build());
        Notification.MediaStyle style = new Notification.MediaStyle()
                .setShowActionsInCompactView(0, 1, 2);
        if (sSession != null) {
            style.setMediaSession(sSession.getSessionToken());
        }
        builder.setStyle(style);
        return builder.build();
    }

    private void showNotification() {
        Notification notification = buildNotification();
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIFICATION_ID, notification,
                    ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
        } else {
            startForeground(NOTIFICATION_ID, notification);
        }
    }

    @Override
    public void onCreate() {
        super.onCreate();
        sInstance = this;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        String action = intent != null ? intent.getAction() : null;
        // Swiped away: the music pauses and the small player stays away (before, the next
        // update showed it again at once).
        if (ACTION_DISMISS.equals(action)) {
            sDismissed = true;
            sDismissPaused = !sPlaying;
            sDismissTime = SystemClock.elapsedRealtime();
            send("pause", 0);
            close();
            return START_NOT_STICKY;
        }
        // At once: a foreground service must show its note within a few seconds.
        showNotification();
        if (ACTION_PREV.equals(action)) {
            send("previous", 0);
        } else if (ACTION_TOGGLE.equals(action)) {
            send("toggle", 0);
        } else if (ACTION_NEXT.equals(action)) {
            send("next", 0);
        }
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy() {
        sInstance = null;
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    // Swiping the app away in the recent apps: the player ends with it.
    @Override
    public void onTaskRemoved(Intent rootIntent) {
        stopForeground(true);
        stopSelf();
        super.onTaskRemoved(rootIntent);
    }
}
