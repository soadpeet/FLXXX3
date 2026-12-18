// AI disclaimer: this file was written autonomously by an AI agent (Claude).
package de.biggo.flxxx3;

import android.media.MediaDescription;
import android.media.browse.MediaBrowser.MediaItem;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.service.media.MediaBrowserService;
import android.util.Log;
import android.util.SparseArray;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

// PLAYER mode in Android Auto: the lists the car shows (playlists, all tracks, queue, history).
// Android Auto asks for the entries of one list at a time (onLoadChildren); the answer comes
// from the QML player (PlayerView, "browse" command) through PlayerService.browseReply().
// Taps on a track and the buttons go to the media session of PlayerService. The app must run
// (the library and the player live in the Qt part): otherwise the car shows a note.
public class FlxBrowserService extends MediaBrowserService {
    private static final String ROOT = "root";
    // Android Auto: lists as lists (not as a grid of tiles).
    private static final String STYLE_SUPPORTED = "android.media.browse.CONTENT_STYLE_SUPPORTED";
    private static final String STYLE_BROWSABLE = "android.media.browse.CONTENT_STYLE_BROWSABLE_HINT";
    private static final String STYLE_PLAYABLE = "android.media.browse.CONTENT_STYLE_PLAYABLE_HINT";
    private static final int STYLE_LIST = 1;
    // Who may see the library: Android Auto, the system and the app itself.
    private static final String[] ALLOWED = {
        "com.google.android.projection.gearhead",
        "com.google.android.carassistant",
        "com.android.systemui",
    };

    static FlxBrowserService sInstance;
    private static final Handler sHandler = new Handler(Looper.getMainLooper());
    private static final SparseArray<Result<List<MediaItem>>> sPending = new SparseArray<>();
    private static int sNextId = 0;
    // The lists Android Auto has asked for: told again when the player changes.
    private static final Set<String> sShown = new HashSet<>();

    @Override
    public void onCreate() {
        super.onCreate();
        sInstance = this;
        PlayerService.ensureSession(getApplicationContext());
        setSessionToken(PlayerService.sessionToken());
    }

    @Override
    public void onDestroy() {
        if (sInstance == this) {
            sInstance = null;
        }
        super.onDestroy();
    }

    @Override
    public BrowserRoot onGetRoot(String clientPackageName, int clientUid, Bundle rootHints) {
        boolean allowed = clientUid == Process.myUid() || clientUid == Process.SYSTEM_UID;
        for (String name : ALLOWED) {
            allowed |= name.equals(clientPackageName);
        }
        if (!allowed) {
            Log.i("FLXXX3", "media browser: " + clientPackageName + " not allowed");
            return null;
        }
        Bundle extras = new Bundle();
        extras.putBoolean(STYLE_SUPPORTED, true);
        extras.putInt(STYLE_BROWSABLE, STYLE_LIST);
        extras.putInt(STYLE_PLAYABLE, STYLE_LIST);
        return new BrowserRoot(ROOT, extras);
    }

    @Override
    public void onLoadChildren(final String parentId, final Result<List<MediaItem>> result) {
        sShown.add(parentId);
        result.detach();
        final int id = ++sNextId;
        sPending.put(id, result);
        if (!PlayerService.browse(id, parentId)) {
            answer(id, null);
            return;
        }
        // No answer: the player is not there (the app shows the DJ view or still starts).
        sHandler.postDelayed(new Runnable() {
            @Override
            public void run() {
                answer(id, null);
            }
        }, 4000);
    }

    // The entries as JSON: [{ id, t (title), s (below), b (opens a list), p (plays) }];
    // null: the note that the app has to run.
    static void answer(int id, String json) {
        Result<List<MediaItem>> result = sPending.get(id);
        if (result == null) {
            return;
        }
        sPending.remove(id);
        List<MediaItem> items = new ArrayList<>();
        try {
            if (json == null) {
                json = "[{\"id\":\"note\",\"t\":\"Open FLXXX3 on the phone\",\"s\":\"in PLAYER mode\"}]";
            }
            JSONArray list = new JSONArray(json);
            for (int i = 0; i < list.length(); i++) {
                JSONObject e = list.getJSONObject(i);
                MediaDescription description = new MediaDescription.Builder()
                        .setMediaId(e.getString("id"))
                        .setTitle(e.optString("t"))
                        .setSubtitle(e.optString("s"))
                        .build();
                int flags = (e.optBoolean("b") ? MediaItem.FLAG_BROWSABLE : 0)
                        | (e.optBoolean("p") ? MediaItem.FLAG_PLAYABLE : 0);
                // (An entry needs one of the two; a note plays nothing.)
                items.add(new MediaItem(description, flags == 0 ? MediaItem.FLAG_PLAYABLE : flags));
            }
        } catch (Exception e) {
            Log.w("FLXXX3", "media browser: " + e);
        }
        result.sendResult(items);
    }

    // The lists changed (queue, history, mode of the app): "" = all that were shown.
    static void changed(final String parentId) {
        sHandler.post(new Runnable() {
            @Override
            public void run() {
                FlxBrowserService service = sInstance;
                if (service == null) {
                    return;
                }
                if (parentId.isEmpty()) {
                    for (String shown : new ArrayList<>(sShown)) {
                        service.notifyChildrenChanged(shown);
                    }
                } else if (sShown.contains(parentId)) {
                    service.notifyChildrenChanged(parentId);
                }
            }
        });
    }
}
