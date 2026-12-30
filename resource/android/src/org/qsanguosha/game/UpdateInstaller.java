package org.qsanguosha.game;

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import androidx.core.content.FileProvider;

import java.io.File;
import java.util.Arrays;

public final class UpdateInstaller extends FileProvider {
    // Called from Qt after the download passes its SHA-256 check. Keep package
    // parsing off the Android UI thread, especially on slower TV devices.
    @SuppressWarnings("deprecation")
    public static void install(Context context, String path) {
        final Context app = context.getApplicationContext();
        new Thread(() -> {
            try {
                PackageManager pm = app.getPackageManager();
                PackageInfo current = pm.getPackageInfo(app.getPackageName(), PackageManager.GET_SIGNATURES);
                PackageInfo next = pm.getPackageArchiveInfo(path, PackageManager.GET_SIGNATURES);
                if (next == null || !current.packageName.equals(next.packageName)
                        || next.signatures == null || next.signatures.length == 0
                        || !Arrays.equals(current.signatures, next.signatures)
                        || next.versionCode < current.versionCode) {
                    Log.w("QSanguosha", "Incompatible update APK");
                    return;
                }
                Uri uri = FileProvider.getUriForFile(app, app.getPackageName() + ".updates", new File(path));
                Intent intent = new Intent(Intent.ACTION_VIEW)
                        .setDataAndType(uri, "application/vnd.android.package-archive")
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
                new Handler(Looper.getMainLooper()).post(() -> {
                    try {
                        app.startActivity(intent);
                    } catch (RuntimeException error) {
                        Log.w("QSanguosha", "Package installer unavailable", error);
                    }
                });
            } catch (PackageManager.NameNotFoundException | RuntimeException error) {
                Log.w("QSanguosha", "Unable to open update APK", error);
            }
        }, "APK check").start();
    }
}
