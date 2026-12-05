package net.openswos.game;

import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.graphics.Insets;
import android.os.Build;
import android.util.DisplayMetrics;
import android.view.DisplayCutout;
import android.view.WindowInsets;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Process;
import android.provider.OpenableColumns;
import android.view.KeyEvent;

import org.libsdl.app.SDLActivity;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.io.OutputStream;
import java.nio.file.FileAlreadyExistsException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import android.widget.Toast;
import java.util.Locale;
import java.util.concurrent.CompletableFuture;

/* SDL's activity, pointed at the game (docs/MOBILE.md): libmain.so is the game, built by
 * packaging/mobile/CMakeLists.txt from the same sources as every other target. */
public class OpenSWOSActivity extends SDLActivity {

    // A link from OpenSWOS Setup's Wi-Fi copy (<scheme>://get?..., include/phone_copy.h) that
    // opened the app, kept until the game takes it (src/mobile.c, over JNI): at the start, or a
    // new one while it waits on its "the game's data" message.
    private static volatile String sLink;

    private static void keep(Intent intent) {
        Uri data = intent != null ? intent.getData() : null;
        if (data != null)
            sLink = data.toString();
    }

    public static String takeLink() {
        String link = sLink;
        sLink = null;
        return link;
    }

    private boolean menuPortrait;
    private volatile int[] portraitSurfaceMetrics = new int[8];

    public int[] getPortraitSurfaceMetrics() {
        return portraitSurfaceMetrics;
    }

    private void updatePortraitSurfaceMetrics() {
        if (mSurface == null || mLayout == null)
            return;
        DisplayMetrics display = new DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(display);
        int[] origin = new int[2];
        mSurface.getLocationOnScreen(origin);
        portraitSurfaceMetrics = new int[] {display.widthPixels, display.heightPixels,
                mLayout.getPaddingLeft(), mLayout.getPaddingTop(), mLayout.getPaddingRight(),
                mLayout.getPaddingBottom(), origin[0], origin[1]};
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        keep(getIntent());
        super.onCreate(savedInstanceState);
        if (mSurface != null)
            mSurface.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> updatePortraitSurfaceMetrics());
        if (mLayout != null) {
            mLayout.setOnApplyWindowInsetsListener((view, insets) -> {
                int left = 0, top = 0, right = 0, bottom = 0;
                if (menuPortrait) {
                    if (Build.VERSION.SDK_INT >= 30) {
                        Insets safe = insets.getInsets(WindowInsets.Type.systemBars()
                                | WindowInsets.Type.displayCutout()
                                | WindowInsets.Type.mandatorySystemGestures());
                        left = safe.left;
                        top = safe.top;
                        right = safe.right;
                        bottom = safe.bottom;
                    } else {
                        left = insets.getSystemWindowInsetLeft();
                        top = insets.getSystemWindowInsetTop();
                        right = insets.getSystemWindowInsetRight();
                        bottom = insets.getSystemWindowInsetBottom();
                        if (Build.VERSION.SDK_INT >= 28) {
                            DisplayCutout cutout = insets.getDisplayCutout();
                            if (cutout != null) {
                                left = Math.max(left, cutout.getSafeInsetLeft());
                                top = Math.max(top, cutout.getSafeInsetTop());
                                right = Math.max(right, cutout.getSafeInsetRight());
                                bottom = Math.max(bottom, cutout.getSafeInsetBottom());
                            }
                        }
                    }
                }
                view.setPadding(left, top, right, bottom);
                view.post(this::updatePortraitSurfaceMetrics);
                return insets;
            });
        }
    }

    // SDL can request orientation again when fullscreen changes. The active
    // native screen remains the authority after the initial landscape boot.
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        runOnUiThread(this::applyMenuOrientation);
    }

    public void setMenuPortrait(boolean portrait) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed())
                return;
            menuPortrait = portrait;
            applyMenuOrientation();
            if (mLayout != null)
                mLayout.requestApplyInsets();
        });
    }

    private void applyMenuOrientation() {
        int orientation = menuPortrait ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT
                : ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE;
        if (getRequestedOrientation() != orientation)
            setRequestedOrientation(orientation);
    }

    @Override
    public void onBackPressed() {
        if (!SDLActivity.nativeGetHintBoolean("SDL_ANDROID_TRAP_BACK_BUTTON", false)) {
            super.onBackPressed();
            return;
        }
        // System gesture callbacks can arrive without an SDL key event.
        onNativeKeyDown(KeyEvent.KEYCODE_BACK);
        onNativeKeyUp(KeyEvent.KEYCODE_BACK);
    }

    private static final int EXPORT_PORTRAIT = 472;
    private boolean portraitExportOpen;

    public void showPortraitExport(boolean success) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || portraitExportOpen)
                return;
            portraitExportOpen = true;
            AlertDialog.Builder dialog = new AlertDialog.Builder(this)
                    .setTitle("Main menu")
                    .setNegativeButton(android.R.string.cancel, (d, w) -> {})
                    .setNeutralButton("Quit", (d, w) -> {
                        onNativeKeyDown(KeyEvent.KEYCODE_ESCAPE);
                        onNativeKeyUp(KeyEvent.KEYCODE_ESCAPE);
                    });
            if (success)
                dialog.setPositiveButton("Export diagnostics", (d, w) -> {
                    Intent picker = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                    picker.addCategory(Intent.CATEGORY_OPENABLE);
                    picker.setType("application/zip");
                    picker.putExtra(Intent.EXTRA_TITLE, "swos-portrait-diagnostics.zip");
                    try {
                        startActivityForResult(picker, EXPORT_PORTRAIT);
                    } catch (RuntimeException error) {
                        Toast.makeText(this, "Unable to open the file picker", Toast.LENGTH_LONG).show();
                    }
                });
            else
                dialog.setMessage("The portrait diagnostics could not be captured.");
            AlertDialog shown = dialog.create();
            shown.setOnDismissListener(d -> portraitExportOpen = false);
            shown.show();
        });
    }

    private void writePortraitExport(Uri uri) {
        boolean success = false;
        try (OutputStream destination = getContentResolver().openOutputStream(uri, "w")) {
            if (destination == null)
                throw new IOException("Missing export stream");
            try (ZipOutputStream zip = new ZipOutputStream(destination)) {
                for (String name : new String[] {"portrait-frame.png", "portrait-geometry.txt"}) {
                    zip.putNextEntry(new ZipEntry(name));
                    try (InputStream input = new FileInputStream(new File(getFilesDir(), name))) {
                        byte[] buffer = new byte[8192];
                        int count;
                        while ((count = input.read(buffer)) != -1)
                            zip.write(buffer, 0, count);
                    }
                    zip.closeEntry();
                }
            }
            success = true;
        } catch (IOException | SecurityException error) {
            android.util.Log.e("SWOSPortrait", "Diagnostic export failed", error);
        }
        final boolean saved = success;
        runOnUiThread(() -> Toast.makeText(this, saved ? "Portrait diagnostics saved"
                : "Unable to save portrait diagnostics", Toast.LENGTH_LONG).show());
    }

    private static final int PICK_TACTIC = 471;
    private static final int MAX_TACTIC_BYTES = 64 * 1024;

    // Called before the native game opens either world's saves.
    public void migrateLegacySaves() {
        File external = getExternalFilesDir(null);
        if (external == null || !external.isDirectory())
            return;
        Path internal = getFilesDir().toPath();
        Path marker = internal.resolve(".legacy-android-saves-v1");
        if (Files.exists(marker))
            return;
        try {
            copyMissingSaves(external.toPath().resolve("save"), internal.resolve("save"));
            Files.createFile(marker);
        } catch (IOException | RuntimeException e) {
            android.util.Log.w("OpenSWOS", "Legacy save migration incomplete", e);
        }
    }

    private static void copyMissingSaves(Path source, Path destination) throws IOException {
        if (Files.isDirectory(source, LinkOption.NOFOLLOW_LINKS)) {
            Files.createDirectories(destination);
            try (var children = Files.newDirectoryStream(source)) {
                for (Path child : children)
                    copyMissingSaves(child, destination.resolve(child.getFileName()));
            }
        } else if (Files.isRegularFile(source, LinkOption.NOFOLLOW_LINKS) && !Files.exists(destination)) {
            Path temporary = Files.createTempFile(destination.getParent(), ".legacy-save-", ".tmp");
            try {
                try (OutputStream output = Files.newOutputStream(temporary)) {
                    Files.copy(source, output);
                }
                try {
                    Files.move(temporary, destination);
                } catch (FileAlreadyExistsException ignored) {
                    // A concurrent launch already copied this file.
                }
            } finally {
                Files.deleteIfExists(temporary);
            }
        }
    }
    private static final byte[] SAVED_TACTICS = new byte[0];
    private static final byte[] TACTIC_READ_ERROR = new byte[1];
    private CompletableFuture<byte[]> tacticChoice;

    private void tacticLog(String message) {
        message = message.replaceAll("[\\p{Cntrl}]", "?");
        android.util.Log.i("SWOSTactics", message);
        try (FileOutputStream log = new FileOutputStream(new File(getFilesDir(), "tactic-load.log"), true)) {
            log.write((message + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException | SecurityException ignored) {
            // Logcat remains available if private storage cannot be written.
        }
    }

    private static native void pumpTacticPickerEvents();

    // Called on SDL's game thread. The dialog and document picker run on Android's UI thread.
    public byte[] pickTactic() {
        CompletableFuture<byte[]> result = new CompletableFuture<>();
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) {
                result.complete(null);
                return;
            }
            tacticChoice = result;
            tacticLog("opening tactic source dialog");
            try {
                showTacticSourceDialog(result);
            } catch (RuntimeException e) {
                tacticLog("tactic source dialog failed: " + e.getClass().getSimpleName());
                result.complete(TACTIC_READ_ERROR);
            }
        });
        while (!result.isDone()) {
            pumpTacticPickerEvents();
            android.os.SystemClock.sleep(10);
        }
        pumpTacticPickerEvents();
        return result.join();
    }

    private void showTacticSourceDialog(CompletableFuture<byte[]> result) {
        new AlertDialog.Builder(this)
                .setTitle("Load tactic")
                .setItems(new String[] {"Browse phone files", "Saved tactics"}, (dialog, choice) -> {
                    if (choice == 1) {
                        tacticLog("selected saved tactics list");
                        result.complete(SAVED_TACTICS);
                        return;
                    }
                    Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                    picker.addCategory(Intent.CATEGORY_OPENABLE);
                    picker.setType("*/*");
                    try {
                        tacticLog("launching Android document picker");
                        startActivityForResult(picker, PICK_TACTIC);
                    } catch (RuntimeException e) {
                        result.complete(TACTIC_READ_ERROR);
                    }
                })
                .setNegativeButton(android.R.string.cancel, (dialog, which) -> {
                    tacticLog("tactic source dialog cancelled");
                    result.complete(null);
                })
                .setOnCancelListener(dialog -> {
                    tacticLog("tactic source dialog dismissed");
                    result.complete(null);
                })
                .show();
    }

    @Override
    protected void onActivityResult(int request, int resultCode, Intent data) {
        super.onActivityResult(request, resultCode, data);
        if (request == EXPORT_PORTRAIT) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null)
                new Thread(() -> writePortraitExport(data.getData()), "PortraitExport").start();
            return;
        }
        if (request != PICK_TACTIC || tacticChoice == null || tacticChoice.isDone())
            return;
        CompletableFuture<byte[]> result = tacticChoice;
        Uri uri = resultCode == RESULT_OK && data != null ? data.getData() : null;
        if (uri == null) {
            tacticLog("Android document picker cancelled");
            result.complete(null);
            return;
        }
        // Android exposes a content URI, not a filesystem path. Avoid logging
        // the document ID, which can contain account details or a full path.
        tacticLog("resolved source=content provider, scheme=" + uri.getScheme());
        try {
            new Thread(() -> result.complete(readTactic(uri)), "TacticImport").start();
        } catch (RuntimeException e) {
            tacticLog("document reader start failed: " + e.getClass().getSimpleName());
            result.complete(TACTIC_READ_ERROR);
        }
    }

    private byte[] readTactic(Uri uri) {
        try {
            try (Cursor info = getContentResolver().query(uri,
                    new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE}, null, null, null)) {
                if (info == null || !info.moveToFirst() || info.isNull(0)) {
                    tacticLog("document filename unavailable");
                    return TACTIC_READ_ERROR;
                }
                String name = info.getString(0);
                long declared = info.getColumnCount() > 1 && !info.isNull(1) ? info.getLong(1) : -1;
                tacticLog("selected filename=" + name + " declared size=" + declared +
                          " expected legacy size=370 maximum=" + MAX_TACTIC_BYTES);
                if (name == null || !name.toUpperCase(Locale.ROOT).endsWith(".TAC")) {
                    tacticLog("document extension rejected");
                    return TACTIC_READ_ERROR;
                }
            }
            try (InputStream input = getContentResolver().openInputStream(uri)) {
                tacticLog("document open result=" + (input == null ? "failed" : "ok"));
                if (input == null)
                    return TACTIC_READ_ERROR;
                ByteArrayOutputStream output = new ByteArrayOutputStream();
                byte[] chunk = new byte[4096];
                for (int count; (count = input.read(chunk)) != -1;) {
                    if (count == 0 || count > MAX_TACTIC_BYTES - output.size()) {
                        tacticLog("document read rejected after bytes=" + output.size() + " next chunk=" + count);
                        return TACTIC_READ_ERROR;
                    }
                    output.write(chunk, 0, count);
                }
                tacticLog("document actual size=" + output.size() + " bytes read=" + output.size());
                return output.size() > 1 ? output.toByteArray() : TACTIC_READ_ERROR;
            }
        } catch (IOException | RuntimeException e) {
            tacticLog("document open/read failed: " + e.getClass().getSimpleName());
            return TACTIC_READ_ERROR;
        }
    }

    @Override
    protected void onDestroy() {
        if (tacticChoice != null)
            tacticChoice.complete(null);
        super.onDestroy();
    }

    // Set by the game once it has its data and plays (src/mobile.c): from then on a link from the
    // setup cannot be taken in place -- the game has its data loaded -- so the app asks, and starts
    // again with it (RestartActivity), where the game copies without asking twice ("&ok=1").
    private static volatile boolean sPlaying;

    public static void gamePlaying() {
        sPlaying = true;
    }

    public void restartSeason(String args) {
        Intent again = new Intent(this, RestartActivity.class);
        again.putExtra("args", args);
        again.putExtra(RestartActivity.EXTRA_PID, Process.myPid());
        again.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(again);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        final Uri data = intent != null ? intent.getData() : null;
        if (data == null || !sPlaying) {
            keep(intent);
            return;
        }
        new AlertDialog.Builder(this)
            .setTitle(getString(R.string.app_name))
            .setMessage("Copy the game's data from the setup? " + getString(R.string.app_name)
                        + " starts again to do it: anything not saved is lost.")
            .setNegativeButton("Not now", null)
            .setPositiveButton("Copy", (d, w) -> {
                Intent again = new Intent(this, RestartActivity.class);
                again.setData(Uri.parse(data.toString() + "&ok=1"));
                again.putExtra(RestartActivity.EXTRA_PID, Process.myPid());
                again.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                startActivity(again);
                Runtime.getRuntime().exit(0);
            })
            .show();
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "main" };
    }

    // The game's command line, from the intent, so a test can start it as
    //   am start -n <app id>/net.openswos.game.OpenSWOSActivity --es args "--version"
    @Override
    protected String[] getArguments() {
        String args = getIntent() != null ? getIntent().getStringExtra("args") : null;
        if (args == null || args.trim().isEmpty())
            return new String[0];
        return args.trim().split("\\s+");
    }
}
