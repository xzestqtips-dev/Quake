package com.cs16q.app;

import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

public class CS16QActivity extends SDLActivity {
    private static final String TAG = "cs16q";

    // libgl4es is loaded first so libmain.so can resolve the GL entry points; "main" must stay last.
    @Override
    protected String[] getLibraries() {
        return new String[] { "gl4es", "SDL3", "main" };
    }

    /**
     * Called from native code (sys_sdl.c) on the SDL thread before the engine starts.
     * Quake reads its data with stdio, which cannot see APK assets, so assets/gamedata/ (id1/pak0.pak,
     * later cstrike/...) is copied to internal storage. Re-copied after every install/update of the APK.
     * Returns the directory to use as Quake's basedir, or null on failure.
     */
    public String prepareGameData() {
        try {
            File dest = new File(getFilesDir(), "gamedata");
            File stampFile = new File(getFilesDir(), "gamedata.stamp");
            String stamp = Long.toString(
                    getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime);
            if (dest.isDirectory() && stampFile.isFile() && stamp.equals(readText(stampFile))) {
                return dest.getAbsolutePath();
            }
            if (!dest.isDirectory() && !dest.mkdirs()) {
                Log.e(TAG, "cannot create " + dest);
                return null;
            }
            copyAssetTree("gamedata", dest);
            writeText(stampFile, stamp);
            return dest.getAbsolutePath();
        } catch (Exception e) {
            Log.e(TAG, "prepareGameData failed", e);
            return null;
        }
    }

    private void copyAssetTree(String assetPath, File out) throws IOException {
        String[] children = getAssets().list(assetPath);
        if (children != null && children.length > 0) {
            if (!out.isDirectory() && !out.mkdirs()) throw new IOException("mkdir " + out);
            for (String name : children) {
                copyAssetTree(assetPath + "/" + name, new File(out, name));
            }
            return;
        }
        // A file (or an empty directory, which open() rejects).
        try (InputStream in = getAssets().open(assetPath);
             OutputStream os = new FileOutputStream(out)) {
            byte[] buf = new byte[1 << 20];
            int n;
            while ((n = in.read(buf)) > 0) os.write(buf, 0, n);
        } catch (java.io.FileNotFoundException e) {
            out.mkdirs();
        }
    }

    private static String readText(File f) throws IOException {
        try (InputStream in = new java.io.FileInputStream(f)) {
            byte[] b = new byte[(int) f.length()];
            int off = 0, n;
            while (off < b.length && (n = in.read(b, off, b.length - off)) > 0) off += n;
            return new String(b, 0, off, "UTF-8");
        }
    }

    private static void writeText(File f, String s) throws IOException {
        try (OutputStream os = new FileOutputStream(f)) {
            os.write(s.getBytes("UTF-8"));
        }
    }
}
