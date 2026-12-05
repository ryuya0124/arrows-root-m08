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

    private final Shizuku.OnBinderReceivedListener binderReceivedListener = () -> {
        try {
            if (Shizuku.checkSelfPermission() == PackageManager.PERMISSION_GRANTED) {
                if (service == null) connect();
                else refreshInfo();
            } else {
                setStatus(R.string.shizuku_permission_title, R.string.shizuku_permission_message);
            }
        } catch (Exception e) {
            setStatus(R.string.shizuku_connect_fail_title, e.getMessage());
        }
    };

    private final Shizuku.OnBinderDeadListener binderDeadListener = () -> {
        service = null;
        binding = false;
        lastStatus = "";
        setStatus(R.string.shizuku_disconnected_title, R.string.shizuku_disconnected_message);
    };

    private final Shizuku.OnRequestPermissionResultListener permissionListener = (code, result) -> {
        if (code == REQUEST && result == PackageManager.PERMISSION_GRANTED) {
            if (service == null) connect();
            else if (pendingStart) startOnService(false);
        } else if (code == REQUEST) {
            setStatus(R.string.shizuku_permission_title, R.string.shizuku_permission_message);
            pendingStart = false;
            setRootButtonsEnabled(true);
        }
    };

    private final ServiceConnection connection = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) {
            service = IUserService.Stub.asInterface(binder);
            binding = false;
            setStatus(R.string.ready_title, R.string.ready_message);
            refreshInfo();
            if (pendingStart) startOnService(false);
        }
        @Override public void onServiceDisconnected(ComponentName name) {
            service = null;
            binding = false;
            setStatus(R.string.shizuku_disconnected_title, R.string.shizuku_disconnected_message);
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
                        handler.post(() -> setStatus(R.string.status_unavailable_title, e.getMessage()));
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
                .setTitle(R.string.warning_dialog_title)
                .setMessage(R.string.warning_dialog_message)
                .setNegativeButton(R.string.back, null)
                .setPositiveButton(R.string.ignore_warning, (dialog, which) -> startOnService(true))
                .show());
        cancelWarningButton.setOnClickListener(v -> cancelWarning());
        findViewById(R.id.copyButton).setOnClickListener(v -> {
            ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
            if (clipboard != null)
                clipboard.setPrimaryClip(ClipData.newPlainText(getString(R.string.clipboard_label), log.getText()));
        });

        Shizuku.addRequestPermissionResultListener(permissionListener, handler);
        Shizuku.addBinderDeadListener(binderDeadListener, handler);
        Shizuku.addBinderReceivedListenerSticky(binderReceivedListener, handler);
        handler.post(poll);
        if (!Shizuku.pingBinder())
            setStatus(R.string.shizuku_waiting_title, R.string.shizuku_waiting_message);
    }

    @Override protected void onDestroy() {
        handler.removeCallbacks(poll);
        Shizuku.removeRequestPermissionResultListener(permissionListener);
        Shizuku.removeBinderReceivedListener(binderReceivedListener);
        Shizuku.removeBinderDeadListener(binderDeadListener);
        super.onDestroy();
    }

    private void onRootClick(boolean disableModules) {
        selectedDisableModules = disableModules;
        pendingStart = true;
        setRootButtonsEnabled(false);
        try {
            if (!Shizuku.pingBinder()) {
                setStatus(R.string.shizuku_start_title, R.string.shizuku_start_message);
                log.setText(R.string.shizuku_start_log);
                pendingStart = false;
                setRootButtonsEnabled(true);
                return;
            }
            if (Shizuku.checkSelfPermission() != PackageManager.PERMISSION_GRANTED) {
                setStatus(R.string.shizuku_permission_wait_title,
                        R.string.shizuku_permission_wait_message);
                Shizuku.requestPermission(REQUEST);
                return;
            }
            if (service == null) connect();
            else startOnService(false);
        } catch (Exception e) {
            pendingStart = false;
            setRootButtonsEnabled(true);
            setStatus(R.string.shizuku_connect_fail_title, e.getMessage());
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
            setStatus(R.string.shizuku_connecting_title, R.string.shizuku_connecting_message);
        } catch (Exception e) {
            binding = false;
            pendingStart = false;
            setRootButtonsEnabled(true);
            setStatus(R.string.connection_failed_title, e.getMessage());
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
                    if (response.equals("started"))
                        setStatus(R.string.running_title, R.string.running_slide_message);
                    else {
                        setStatus(R.string.start_rejected_title, startResponse(response));
                        setRootButtonsEnabled(!rootActive);
                        continueButton.setEnabled(true);
                    }
                });
            } catch (Exception e) {
                handler.post(() -> {
                    setStatus(R.string.start_failed_title, e.getMessage());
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
                handler.post(() -> setStatus(R.string.warning_cancel_failed_title, e.getMessage()));
            }
        }, "cancel-warning").start();
    }

    private void renderStatus(String status) {
        if (status.equals(lastStatus)) return;
        lastStatus = status;
        log.setText(status);
        if (status.startsWith("STATE=SUCCESS")) {
            rootActive = true;
            setStatus(R.string.ksu_active_title, R.string.ksu_active_message);
            button.setText(R.string.ksu_active_title);
            setRootButtonsEnabled(false);
            continueButton.setVisibility(View.GONE);
            cancelWarningButton.setVisibility(View.GONE);
            refreshInfo();
        } else if (status.startsWith("STATE=WARNING")) {
            selectedDisableModules = status.contains("MODULE_MODE=disabled");
            setStatus(R.string.device_mismatch_title, R.string.device_mismatch_message);
            setRootButtonsEnabled(false);
            continueButton.setEnabled(true);
            continueButton.setVisibility(View.VISIBLE);
            cancelWarningButton.setVisibility(View.VISIBLE);
        } else if (status.startsWith("STATE=FAILED")) {
            setStatus(R.string.operation_failed_title, R.string.operation_failed_message);
            setRootButtonsEnabled(false);
            continueButton.setVisibility(View.GONE);
            cancelWarningButton.setVisibility(View.GONE);
        } else if (status.startsWith("STATE=RUNNING")) {
            setStatus(R.string.running_title, R.string.running_wait_message);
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
                int rootLabel = "active".equals(root) ? R.string.root_active
                        : "absent".equals(root) ? R.string.root_absent : R.string.root_unknown;
                String summary = getString(R.string.device_summary, patch, kernel, shizuku,
                        selinux, getString(rootLabel));
                handler.post(() -> {
                    details.setText(summary);
                    if ("active".equals(root)) {
                        rootActive = true;
                        if (!lastStatus.startsWith("STATE=SUCCESS"))
                            setStatus(R.string.ksu_active_title, R.string.ksu_existing_message);
                        button.setText(R.string.ksu_active_title);
                        setRootButtonsEnabled(false);
                    } else if ("absent".equals(root)) {
                        rootActive = false;
                        button.setText(R.string.start_root);
                        if (lastStatus.startsWith("STATE=IDLE")) {
                            setStatus(R.string.ready_title, R.string.ready_message);
                            setRootButtonsEnabled(true);
                        }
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

    private void setStatus(int title, int message) {
        setStatus(getString(title), getString(message));
    }

    private void setStatus(int title, String message) {
        setStatus(getString(title), message);
    }

    private String startResponse(String response) {
        switch (response) {
            case "already running": return getString(R.string.already_running);
            case "already succeeded": return getString(R.string.already_succeeded);
            case "one attempt already made in this service":
                return getString(R.string.attempt_already_made);
            case "device warning awaits confirmation":
                return getString(R.string.warning_awaits_confirmation);
            case "root mode changed; cancel warning first":
                return getString(R.string.mode_changed);
            case "no device warning to override":
                return getString(R.string.no_warning_to_override);
            default: return response;
        }
    }

    private void setRootButtonsEnabled(boolean enabled) {
        button.setEnabled(enabled);
        safeButton.setEnabled(enabled);
    }
}
