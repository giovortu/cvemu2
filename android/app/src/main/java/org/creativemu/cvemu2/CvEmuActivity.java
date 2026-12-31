package org.creativemu.cvemu2;

import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.os.Bundle;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;

/**
 * Thin SDLActivity subclass for CreatiVemu2.
 *
 * The native side (main.cpp/menu.cpp, built as libmain.so) is unmodified
 * from the desktop build except for platform-specific root-dir resolution.
 * On Android there is no real executable path to resolve bios/roms/
 * snapshots against, so this activity extracts the bios/ and roms/ assets
 * bundled in the APK to the app's external files directory (the same path
 * returned by SDL_AndroidGetExternalStoragePath(), which menu.cpp uses as
 * rootDir on Android) before the native code runs.
 */
public class CvEmuActivity extends SDLActivity {
    private static final String TAG = "CvEmuActivity";
    private static final String[] ASSET_DIRS = { "bios", "roms", "assets" };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        extractAssetsIfNeeded();
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        // SDL2's Android_OnPadDown() intercepts SOURCE_DPAD devices (such as
        // Android TV remotes) even when SDL_HINT_TV_REMOTE_AS_JOYSTICK=0 and
        // remaps KEYCODE_DPAD_CENTER -> SDL_CONTROLLER_BUTTON_A -> SDL_SCANCODE_RETURN.
        // Bypass that remap for non-gamepad devices so DPAD_CENTER reaches SDL as
        // SDLK_SELECT (menu confirm in modal UI, Fire 1 in-game) without breaking
        // SDLK_RETURN (CreatiVision RETURN / Virtual Keypad CR).
        if (!SDLActivity.mBrokenLibraries && event.getKeyCode() == KeyEvent.KEYCODE_DPAD_CENTER) {
            InputDevice dev = InputDevice.getDevice(event.getDeviceId());
            int sources = (dev != null) ? dev.getSources() : event.getSource();
            boolean isGamepad =
                ((sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD) ||
                ((sources & InputDevice.SOURCE_CLASS_JOYSTICK) != 0);
            if (!isGamepad) {
                int action = event.getAction();
                if (action == KeyEvent.ACTION_DOWN) {
                    if (event.getRepeatCount() == 0) {
                        SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_DPAD_CENTER);
                    }
                    return true;
                } else if (action == KeyEvent.ACTION_UP) {
                    SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_DPAD_CENTER);
                    return true;
                }
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private void extractAssetsIfNeeded() {
        File externalDir = getExternalFilesDir(null);
        if (externalDir == null) {
            Log.e(TAG, "No external files dir available, skipping asset extraction");
            return;
        }

        String buildStamp = getAppUpdateStamp();
        File marker = new File(externalDir, ".assets_extracted");
        if (marker.exists() && buildStamp.equals(readMarker(marker))) {
            return;
        }

        AssetManager assets = getAssets();
        for (String dir : ASSET_DIRS) {
            copyAssetFolder(assets, dir, new File(externalDir, dir));
        }

        try (FileOutputStream out = new FileOutputStream(marker)) {
            out.write(buildStamp.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            Log.e(TAG, "Failed to write asset extraction marker", e);
        }
    }

    private String getAppUpdateStamp() {
        try {
            PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            return info.versionName + ":" + info.lastUpdateTime;
        } catch (PackageManager.NameNotFoundException e) {
            return "unknown";
        }
    }

    private String readMarker(File marker) {
        try (BufferedReader reader = new BufferedReader(new FileReader(marker))) {
            String line = reader.readLine();
            return line != null ? line.trim() : "";
        } catch (IOException e) {
            return "";
        }
    }

    private void copyAssetFolder(AssetManager assets, String assetPath, File destDir) {
        String[] files;
        try {
            files = assets.list(assetPath);
        } catch (IOException e) {
            Log.e(TAG, "Failed to list assets in " + assetPath, e);
            return;
        }

        if (files == null || files.length == 0) {
            return;
        }

        if (!destDir.exists() && !destDir.mkdirs()) {
            Log.e(TAG, "Failed to create directory " + destDir);
            return;
        }

        for (String file : files) {
            String childAssetPath = assetPath + "/" + file;
            File destFile = new File(destDir, file);
            String[] children;
            try {
                children = assets.list(childAssetPath);
            } catch (IOException e) {
                children = null;
            }

            if (children != null && children.length > 0) {
                copyAssetFolder(assets, childAssetPath, destFile);
            } else {
                copyAssetFile(assets, childAssetPath, destFile);
            }
        }
    }

    private void copyAssetFile(AssetManager assets, String assetPath, File destFile) {
        try (InputStream in = assets.open(assetPath);
             OutputStream out = new FileOutputStream(destFile)) {
            byte[] buffer = new byte[8192];
            int read;
            while ((read = in.read(buffer)) != -1) {
                out.write(buffer, 0, read);
            }
        } catch (IOException e) {
            Log.e(TAG, "Failed to copy asset " + assetPath + " to " + destFile, e);
        }
    }
}
