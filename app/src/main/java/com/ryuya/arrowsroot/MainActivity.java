package com.ryuya.arrowsroot;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.graphics.Insets;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.view.View;
import android.view.WindowInsets;
import android.widget.TextView;

import androidx.appcompat.app.AppCompatActivity;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.color.DynamicColors;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;

import rikka.shizuku.Shizuku;

public class MainActivity extends AppCompatActivity {
    private static final int REQUEST = 1026;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private IUserService service;
    private boolean binding;
    private boolean pendingStart;
    private boolean selectedDisableModules;
    private boolean rootActive;
    private TextView statusTitle;
    private TextView statusMessage;
    private TextView details;
    private TextView log;
    private MaterialButton button;
    private MaterialButton safeButton;
    private MaterialButton continueButton;
    private MaterialButton cancelWarningButton;
    private String lastStatus = "";

    private final Shizuku.OnRequestPermissionResultListener permissionListener = (code, result) -> {
        if (code == REQUEST && result == PackageManager.PERMISSION_GRANTED) {
            if (service == null) connect();
            else if (pendingStart) startOnService(false);
        } else if (code == REQUEST) {
            setStatus("Shizukuの許可が必要です", "許可後にもう一度起動してください。");
            pendingStart = false;
            setRootButtonsEnabled(true);
        }
    };

    private final ServiceConnection connection = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) {
            service = IUserService.Stub.asInterface(binder);
            binding = false;
            setStatus("準備完了", "端末の状態を確認しています。");
            refreshInfo();
            if (pendingStart) startOnService(false);
        }
        @Override public void onServiceDisconnected(ComponentName name) {
            service = null;
            binding = false;
            setStatus("Shizukuとの接続が切れました", "Shizukuを確認してください。");
        }
    };

    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (service != null) {
                new Thread(() -> {
                    try {
                        String status = service.status();
                        handler.post(() -> renderStatus(status));
                    } catch (Exception e) {
                        handler.post(() -> setStatus("状態を取得できません", e.getMessage()));
                    }
                }, "status-poll").start();
            }
            handler.postDelayed(this, 1500);
        }
    };

    @Override protected void onCreate(Bundle state) {
        DynamicColors.applyToActivityIfAvailable(this);
        super.onCreate(state);
        getWindow().setDecorFitsSystemWindows(false);
        setContentView(R.layout.activity_main);
        View root = findViewById(R.id.root);
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars());
            view.setPadding(0, bars.top, 0, bars.bottom);
            return insets;
        });

        statusTitle = findViewById(R.id.statusTitle);
        statusMessage = findViewById(R.id.statusMessage);
        details = findViewById(R.id.deviceDetails);
        log = findViewById(R.id.logText);
        button = findViewById(R.id.rootButton);
        safeButton = findViewById(R.id.safeRootButton);
        continueButton = findViewById(R.id.continueButton);
        cancelWarningButton = findViewById(R.id.cancelWarningButton);
        button.setOnClickListener(v -> onRootClick(false));
        safeButton.setOnClickListener(v -> onRootClick(true));
        continueButton.setOnClickListener(v -> new MaterialAlertDialogBuilder(this)
                .setTitle("端末情報の不一致を無視しますか？")
                .setMessage("検証済みのM08と端末情報が異なります。処理を続けると端末がクラッシュまたは再起動する可能性があります。カーネルなどの必須確認は解除されません。")
                .setNegativeButton("戻る", null)
                .setPositiveButton("警告を無視して続行", (dialog, which) -> startOnService(true))
                .show());
        cancelWarningButton.setOnClickListener(v -> cancelWarning());
        findViewById(R.id.copyButton).setOnClickListener(v -> {
            ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
            if (clipboard != null)
                clipboard.setPrimaryClip(ClipData.newPlainText("arrows root M08", log.getText()));
        });

        Shizuku.addRequestPermissionResultListener(permissionListener);
        handler.post(poll);
        try {
            if (Shizuku.pingBinder()
                    && Shizuku.checkSelfPermission() == PackageManager.PERMISSION_GRANTED)
                connect();
            else setStatus("Shizukuを確認してください", "ADB shellモードで起動してからボタンを押してください。");
        } catch (Exception e) {
            setStatus("Shizukuを確認してください", "ADB shellモードで起動してからボタンを押してください。");
        }
    }

    @Override protected void onDestroy() {
        handler.removeCallbacks(poll);
        Shizuku.removeRequestPermissionResultListener(permissionListener);
        super.onDestroy();
    }

    private void onRootClick(boolean disableModules) {
        selectedDisableModules = disableModules;
        pendingStart = true;
        setRootButtonsEnabled(false);
        try {
            if (!Shizuku.pingBinder()) {
                setStatus("Shizukuを起動してください", "ワイヤレスデバッグかADBのshellモードが必要です。");
                log.setText("Shizukuアプリでサーバーを起動してから、もう一度押してください。\n"
                        + "TimerRootにはuid 2000のshell権限が必要です。");
                pendingStart = false;
                setRootButtonsEnabled(true);
                return;
            }
            if (Shizuku.checkSelfPermission() != PackageManager.PERMISSION_GRANTED) {
                setStatus("Shizukuの許可を待っています", "表示される権限ダイアログを確認してください。");
                Shizuku.requestPermission(REQUEST);
                return;
            }
            if (service == null) connect();
            else startOnService(false);
        } catch (Exception e) {
            pendingStart = false;
            setRootButtonsEnabled(true);
            setStatus("Shizukuに接続できません", e.getMessage());
        }
    }

    private void connect() {
        if (binding || service != null) return;
        binding = true;
        try {
            Shizuku.UserServiceArgs args = new Shizuku.UserServiceArgs(
                    new ComponentName(getPackageName(), UserService.class.getName()))
                    .daemon(false).processNameSuffix("m08").debuggable(false).version(2);
            Shizuku.bindUserService(args, connection);
            setStatus("Shizukuに接続中", "shell権限を確認しています。");
        } catch (Exception e) {
            binding = false;
            pendingStart = false;
            setRootButtonsEnabled(true);
            setStatus("接続に失敗しました", e.getMessage());
        }
    }

    private void startOnService(boolean ignoreDeviceWarning) {
        pendingStart = false;
        setRootButtonsEnabled(false);
        continueButton.setEnabled(false);
        new Thread(() -> {
            try {
                String response = service.start(getPackageCodePath(), selectedDisableModules,
                        ignoreDeviceWarning);
                handler.post(() -> {
                    if (response.equals("started")) setStatus("実行中", "起動ごとのslideを測定します。");
                    else {
                        setStatus("開始できません", response);
                        setRootButtonsEnabled(!rootActive);
                        continueButton.setEnabled(true);
                    }
                });
            } catch (Exception e) {
                handler.post(() -> {
                    setStatus("開始に失敗しました", e.getMessage());
                    setRootButtonsEnabled(!rootActive);
                    continueButton.setEnabled(true);
                });
            }
        }, "start-root").start();
    }

    private void cancelWarning() {
        new Thread(() -> {
            try {
                service.cancelWarning();
                handler.post(() -> renderStatus("STATE=IDLE\n"));
            } catch (Exception e) {
                handler.post(() -> setStatus("警告を閉じられません", e.getMessage()));
            }
        }, "cancel-warning").start();
    }

    private void renderStatus(String status) {
        if (status.equals(lastStatus)) return;
        lastStatus = status;
        log.setText(status);
        if (status.startsWith("STATE=SUCCESS")) {
            rootActive = true;
            setStatus("KernelSU動作中", "uid 0とSELinux Enforcingを確認しました。");
            button.setText("KernelSU動作中");
            setRootButtonsEnabled(false);
            continueButton.setVisibility(View.GONE);
            cancelWarningButton.setVisibility(View.GONE);
            refreshInfo();
        } else if (status.startsWith("STATE=WARNING")) {
            selectedDisableModules = status.contains("MODULE_MODE=disabled");
            setStatus("端末情報が一致しません", "実行ログの差異を確認してから選択してください。");
            setRootButtonsEnabled(false);
            continueButton.setEnabled(true);
            continueButton.setVisibility(View.VISIBLE);
            cancelWarningButton.setVisibility(View.VISIBLE);
        } else if (status.startsWith("STATE=FAILED")) {
            setStatus("処理を完了できませんでした", "実行ログで原因を確認してください。");
            setRootButtonsEnabled(false);
            continueButton.setVisibility(View.GONE);
            cancelWarningButton.setVisibility(View.GONE);
        } else if (status.startsWith("STATE=RUNNING")) {
            setStatus("実行中", "端末を操作せず、結果を待ってください。");
            setRootButtonsEnabled(false);
            continueButton.setVisibility(View.GONE);
            cancelWarningButton.setVisibility(View.GONE);
        } else if (status.startsWith("STATE=IDLE")) {
            setRootButtonsEnabled(!rootActive);
            continueButton.setVisibility(View.GONE);
            cancelWarningButton.setVisibility(View.GONE);
        }
    }

    private void refreshInfo() {
        new Thread(() -> {
            try {
                String info = service.info();
                String kernel = value(info, "kernel");
                String patch = value(info, "patch");
                String selinux = value(info, "selinux");
                String shizuku = value(info, "uid");
                String root = value(info, "root");
                String summary = "FCNT M08  ·  " + patch + " パッチ\n"
                        + kernel + "\n"
                        + "Shizuku uid " + shizuku + "  ·  SELinux " + selinux + "\n"
                        + "KernelSU root: " + root;
                handler.post(() -> {
                    details.setText(summary);
                    if ("active".equals(root)) {
                        rootActive = true;
                        if (!lastStatus.startsWith("STATE=SUCCESS"))
                            setStatus("KernelSU動作中", "現在のrootを維持しています。");
                        button.setText("KernelSU動作中");
                        setRootButtonsEnabled(false);
                    }
                });
            } catch (Exception ignored) { }
        }, "m08-info").start();
    }

    private static String value(String raw, String key) {
        for (String line : raw.split("\n")) {
            if (line.startsWith(key + "=")) return line.substring(key.length() + 1);
        }
        return "?";
    }

    private void setStatus(String title, String message) {
        statusTitle.setText(title);
        statusMessage.setText(message == null ? "" : message);
    }

    private void setRootButtonsEnabled(boolean enabled) {
        button.setEnabled(enabled);
        safeButton.setEnabled(enabled);
    }
}
