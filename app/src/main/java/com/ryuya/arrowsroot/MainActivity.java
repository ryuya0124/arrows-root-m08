package com.ryuya.arrowsroot;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.transition.TransitionManager;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.ImageView;
import android.widget.RadioGroup;
import android.widget.TextView;

import androidx.activity.EdgeToEdge;
import androidx.annotation.AttrRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.StringRes;
import androidx.appcompat.app.AppCompatActivity;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.color.DynamicColors;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.progressindicator.LinearProgressIndicator;

import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.atomic.AtomicBoolean;

import rikka.shizuku.Shizuku;

/**
 * arrows M08 向け一時 root 起動アプリのメイン画面。
 * Shizuku UserService との接続状態・端末環境・実行ログを表示し、root 起動操作を提供する。
 */
public class MainActivity extends AppCompatActivity {
    private static final int PERMISSION_REQUEST_CODE = 1026;
    private static final long POLL_INTERVAL_ACTIVE_MS = 900L;
    private static final long POLL_INTERVAL_IDLE_MS = 2000L;
    private static final long COPY_FEEDBACK_DURATION_MS = 1600L;

    /** ステータスカードの視覚トーンを表す列挙型。 */
    private enum StatusTone {
        NEUTRAL,
        READY,
        PROGRESS,
        SUCCESS,
        WARNING,
        ERROR
    }

    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final ExecutorService pollExecutor = createSingleExecutor("m08-status");
    private final ExecutorService actionExecutor = createSingleExecutor("m08-action");
    private final AtomicBoolean pollInFlight = new AtomicBoolean(false);
    private final AtomicBoolean infoInFlight = new AtomicBoolean(false);

    private volatile IUserService service;
    private Shizuku.UserServiceArgs userServiceArgs;
    private boolean userServiceBound;
    private boolean binding;
    private boolean deviceInfoLoaded;
    private boolean selectedDisableModules;
    private String selectedVariant = "next";
    private boolean selectedSpoofedManager;
    private boolean managerChoiceInitialized;
    private boolean hasCompatibleManager;
    private boolean rootActive;
    private boolean pollingActive;
    private String lastStatus = "";
    private StatusTone currentTone;

    private ViewGroup contentContainer;
    private ViewGroup actionDock;
    private MaterialCardView statusCard;
    private ImageView statusIcon;
    private TextView statusLabel;
    private TextView statusTitle;
    private TextView statusMessage;
    private LinearProgressIndicator statusProgress;

    private TextView rootStateBadge;
    private TextView devicePlaceholder;
    private View deviceInfoGroup;
    private TextView patchValue;
    private TextView shizukuValue;
    private TextView selinuxValue;
    private TextView kernelValue;
    private TextView ksuManagerValue;
    private TextView nextManagerValue;
    private TextView susfsValue;

    private TextView logText;
    private MaterialButton copyButton;
    private View rootActionsGroup;
    private View warningActionsGroup;
    private MaterialButton rootButton;
    private MaterialButton safeRootButton;
    private MaterialButton continueButton;
    private MaterialButton cancelWarningButton;
    private RadioGroup variantGroup;
    private TextView managerEmptyView;
    private MaterialButton susfsReleaseButton;

    private final Runnable resetCopyButtonTask = () -> {
        if (isActivityUnavailable()) return;
        copyButton.setText(R.string.copy_log);
        copyButton.setIconResource(R.drawable.ic_copy);
    };

    private final Shizuku.OnBinderReceivedListener binderReceivedListener = () -> {
        if (isActivityUnavailable()) return;
        try {
            if (Shizuku.checkSelfPermission() == PackageManager.PERMISSION_GRANTED) {
                if (service == null) connect();
                else refreshInfo();
            } else {
                setStatus(StatusTone.NEUTRAL, R.string.shizuku_permission_title,
                        R.string.shizuku_permission_message);
                setRootButtonsEnabled(!rootActive);
            }
        } catch (Exception e) {
            setStatus(StatusTone.ERROR, R.string.shizuku_connect_fail_title, e.getMessage());
            setRootButtonsEnabled(!rootActive);
        }
    };

    private final Shizuku.OnBinderDeadListener binderDeadListener = () -> {
        if (isActivityUnavailable()) return;
        handleServiceDisconnected();
    };

    private final Shizuku.OnRequestPermissionResultListener permissionListener = (code, result) -> {
        if (isActivityUnavailable()) return;
        if (code != PERMISSION_REQUEST_CODE) return;
        if (result == PackageManager.PERMISSION_GRANTED) {
            if (service == null) connect();
            else refreshInfo();
        } else {
            setStatus(StatusTone.NEUTRAL, R.string.shizuku_permission_title,
                    R.string.shizuku_permission_message);
            setRootButtonsEnabled(!rootActive);
        }
    };

    private final ServiceConnection connection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            if (isActivityUnavailable()) return;
            service = IUserService.Stub.asInterface(binder);
            binding = false;
            setStatus(StatusTone.READY, R.string.ready_title, R.string.ready_message);
            refreshInfo();
            requestPollNow();
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            if (isActivityUnavailable()) return;
            handleServiceDisconnected();
        }
    };

    private final Runnable pollTask = new Runnable() {
        @Override
        public void run() {
            if (!pollingActive || isActivityUnavailable() || pollExecutor.isShutdown()) return;
            IUserService current = service;
            if (current != null && pollInFlight.compareAndSet(false, true)) {
                boolean submitted = submitTask(pollExecutor, () -> {
                    try {
                        String status = current.status();
                        postIfAlive(current, () -> renderStatus(status));
                    } catch (Exception e) {
                        postIfAlive(current, () -> setStatus(StatusTone.ERROR,
                                R.string.status_unavailable_title, e.getMessage()));
                    } finally {
                        pollInFlight.set(false);
                    }
                });
                if (!submitted) pollInFlight.set(false);
            }
            long delay = lastStatus.startsWith("STATE=RUNNING")
                    ? POLL_INTERVAL_ACTIVE_MS
                    : POLL_INTERVAL_IDLE_MS;
            mainHandler.postDelayed(this, delay);
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        DynamicColors.applyToActivityIfAvailable(this);
        EdgeToEdge.enable(this);
        super.onCreate(state);
        setContentView(R.layout.activity_main);

        bindViews();
        applyEdgeToEdgeInsets();
        bindAppVersion();
        setupListeners();

        Shizuku.addRequestPermissionResultListener(permissionListener, mainHandler);
        Shizuku.addBinderDeadListener(binderDeadListener, mainHandler);
        Shizuku.addBinderReceivedListenerSticky(binderReceivedListener, mainHandler);
        if (!Shizuku.pingBinder()) {
            setStatus(StatusTone.NEUTRAL, R.string.shizuku_waiting_title,
                    R.string.shizuku_waiting_message);
        } else {
            applyStatusTone(StatusTone.PROGRESS);
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        pollingActive = true;
        requestPollNow();
    }

    @Override
    protected void onStop() {
        pollingActive = false;
        mainHandler.removeCallbacks(pollTask);
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        pollingActive = false;
        mainHandler.removeCallbacksAndMessages(null);
        Shizuku.removeRequestPermissionResultListener(permissionListener);
        Shizuku.removeBinderReceivedListener(binderReceivedListener);
        Shizuku.removeBinderDeadListener(binderDeadListener);
        if (userServiceBound && userServiceArgs != null) {
            userServiceBound = false;
            try {
                // 画面の再生成後もサービスの状態を保持し、この画面の接続だけを解除する。
                Shizuku.unbindUserService(userServiceArgs, connection, false);
            } catch (Exception ignored) { }
        }
        service = null;
        binding = false;
        pollExecutor.shutdownNow();
        actionExecutor.shutdownNow();
        super.onDestroy();
    }

    /** レイアウト上の各ビュー参照を初期化する。 */
    private void bindViews() {
        contentContainer = findViewById(R.id.contentContainer);
        actionDock = findViewById(R.id.actionDock);
        statusCard = findViewById(R.id.statusCard);
        statusIcon = findViewById(R.id.statusIcon);
        statusLabel = findViewById(R.id.statusLabel);
        statusTitle = findViewById(R.id.statusTitle);
        statusMessage = findViewById(R.id.statusMessage);
        statusProgress = findViewById(R.id.statusProgress);

        rootStateBadge = findViewById(R.id.rootStateBadge);
        devicePlaceholder = findViewById(R.id.devicePlaceholder);
        deviceInfoGroup = findViewById(R.id.deviceInfoGroup);
        patchValue = findViewById(R.id.patchValue);
        shizukuValue = findViewById(R.id.shizukuValue);
        selinuxValue = findViewById(R.id.selinuxValue);
        kernelValue = findViewById(R.id.kernelValue);
        ksuManagerValue = findViewById(R.id.ksuManagerValue);
        nextManagerValue = findViewById(R.id.nextManagerValue);
        susfsValue = findViewById(R.id.susfsValue);

        logText = findViewById(R.id.logText);
        copyButton = findViewById(R.id.copyButton);
        rootActionsGroup = findViewById(R.id.rootActionsGroup);
        warningActionsGroup = findViewById(R.id.warningActionsGroup);
        rootButton = findViewById(R.id.rootButton);
        safeRootButton = findViewById(R.id.safeRootButton);
        continueButton = findViewById(R.id.continueButton);
        cancelWarningButton = findViewById(R.id.cancelWarningButton);
        variantGroup = findViewById(R.id.variantGroup);
        managerEmptyView = findViewById(R.id.managerEmptyView);
        susfsReleaseButton = findViewById(R.id.susfsReleaseButton);
    }

    /** システムバーとカットアウトに合わせて上下左右のパディングを適用する。 */
    private void applyEdgeToEdgeInsets() {
        View root = findViewById(R.id.root);
        View contentScroll = findViewById(R.id.contentScroll);
        final int baseRootLeft = root.getPaddingLeft();
        final int baseRootTop = root.getPaddingTop();
        final int baseRootRight = root.getPaddingRight();
        final int baseRootBottom = root.getPaddingBottom();

        final int baseScrollLeft = contentScroll.getPaddingLeft();
        final int baseScrollTop = contentScroll.getPaddingTop();
        final int baseScrollRight = contentScroll.getPaddingRight();
        final int baseScrollBottom = contentScroll.getPaddingBottom();

        final int baseDockLeft = actionDock.getPaddingLeft();
        final int baseDockTop = actionDock.getPaddingTop();
        final int baseDockRight = actionDock.getPaddingRight();
        final int baseDockBottom = actionDock.getPaddingBottom();

        root.setOnApplyWindowInsetsListener((view, insets) -> {
            Insets bars = insets.getInsets(
                    WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            // ステータスバー領域にはスクロール中のUIが重ならないようルート側で上余白を確保する
            view.setPadding(
                    baseRootLeft,
                    baseRootTop + bars.top,
                    baseRootRight,
                    baseRootBottom);
            contentScroll.setPadding(
                    baseScrollLeft + bars.left,
                    baseScrollTop,
                    baseScrollRight + bars.right,
                    baseScrollBottom);
            actionDock.setPadding(
                    baseDockLeft + bars.left,
                    baseDockTop,
                    baseDockRight + bars.right,
                    baseDockBottom + bars.bottom);
            return insets;
        });
        root.requestApplyInsets();
    }

    /** パッケージ情報からバージョン名を読み取りヘッダーに表示する。 */
    private void bindAppVersion() {
        TextView versionView = findViewById(R.id.appVersion);
        try {
            PackageInfo info = getPackageManager().getPackageInfo(
                    getPackageName(), PackageManager.PackageInfoFlags.of(0));
            if (info.versionName != null && !info.versionName.isEmpty()) {
                versionView.setText(getString(R.string.version_format, info.versionName));
                return;
            }
        } catch (Exception ignored) { }
        versionView.setVisibility(View.GONE);
    }

    /** 各ボタンのクリックイベントを設定する。 */
    private void setupListeners() {
        rootButton.setOnClickListener(v -> onRootClick(false));
        safeRootButton.setOnClickListener(v -> onRootClick(true));
        continueButton.setOnClickListener(v -> new MaterialAlertDialogBuilder(this)
                .setIcon(R.drawable.ic_warning)
                .setTitle(R.string.warning_dialog_title)
                .setMessage(R.string.warning_dialog_message)
                .setNegativeButton(R.string.back, null)
                .setPositiveButton(R.string.ignore_warning, (dialog, which) -> startOnService(true))
                .show());
        cancelWarningButton.setOnClickListener(v -> cancelWarning());
        copyButton.setOnClickListener(v -> copyLogToClipboard(v));
        susfsReleaseButton.setOnClickListener(v -> openProject(
                "https://github.com/inforcqb/susfs4ksu-for-lkm/releases/tag/v2.4.0-r9"));
    }

    private void openProject(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (android.content.ActivityNotFoundException ignored) {
            setStatus(StatusTone.WARNING, R.string.link_open_failed_title,
                    R.string.link_open_failed_message);
        }
    }

    /** 実行ログをクリップボードへコピーし、一時的な確認表示を行う。 */
    private void copyLogToClipboard(View anchor) {
        ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard == null) return;
        clipboard.setPrimaryClip(ClipData.newPlainText(
                getString(R.string.clipboard_label), logText.getText()));
        anchor.performHapticFeedback(HapticFeedbackConstants.CONFIRM);
        copyButton.setText(R.string.copied_log);
        copyButton.setIconResource(R.drawable.ic_check);
        mainHandler.removeCallbacks(resetCopyButtonTask);
        mainHandler.postDelayed(resetCopyButtonTask, COPY_FEEDBACK_DURATION_MS);
    }

    /** root 起動ボタン押下時の Shizuku 状態・権限確認と処理開始を行う。 */
    private void onRootClick(boolean disableModules) {
        try {
            if (!Shizuku.pingBinder()) {
                setStatus(StatusTone.NEUTRAL, R.string.shizuku_start_title,
                        R.string.shizuku_start_message);
                logText.setText(R.string.shizuku_start_log);
                setRootButtonsEnabled(!rootActive);
                return;
            }
            if (Shizuku.checkSelfPermission() != PackageManager.PERMISSION_GRANTED) {
                setRootButtonsEnabled(false);
                setStatus(StatusTone.PROGRESS, R.string.shizuku_permission_wait_title,
                        R.string.shizuku_permission_wait_message);
                Shizuku.requestPermission(PERMISSION_REQUEST_CODE);
                return;
            }
            if (service == null) {
                setRootButtonsEnabled(false);
                connect();
                return;
            }
        } catch (Exception e) {
            setRootButtonsEnabled(!rootActive);
            setStatus(StatusTone.ERROR, R.string.shizuku_connect_fail_title, e.getMessage());
            return;
        }

        // 端末情報が未取得なら、情報を更新して次の操作を待つ。
        if (!deviceInfoLoaded) {
            setStatus(StatusTone.READY, R.string.ready_title, R.string.ready_message);
            refreshInfo();
            setRootButtonsEnabled(!rootActive);
            return;
        }
        int selected = variantGroup.getCheckedRadioButtonId();
        if (!hasCompatibleManager || !isVisibleChoice(selected)) {
            setRootButtonsEnabled(!rootActive);
            return;
        }

        final String variant;
        final boolean spoofed;
        if (selected == R.id.next7Choice) {
            variant = "next7";
            spoofed = false;
        } else if (selected == R.id.next7SpoofedChoice) {
            variant = "next7";
            spoofed = true;
        } else if (selected == R.id.nextChoice) {
            variant = "next";
            spoofed = false;
        } else if (selected == R.id.nextSpoofedChoice) {
            variant = "next";
            spoofed = true;
        } else if (selected == R.id.ksuChoice) {
            variant = "ksu";
            spoofed = false;
        } else {
            setRootButtonsEnabled(!rootActive);
            return;
        }
        selectedDisableModules = disableModules;
        selectedVariant = variant;
        selectedSpoofedManager = spoofed;
        startOnService(false);
    }

    private boolean isVisibleChoice(int choiceId) {
        if (choiceId == View.NO_ID) return false;
        View choice = variantGroup.findViewById(choiceId);
        return choice != null && choice.getVisibility() == View.VISIBLE;
    }

    /** Shizuku UserService へバインドする。 */
    private void connect() {
        if (isActivityUnavailable() || binding || service != null) return;
        binding = true;
        try {
            if (userServiceArgs == null) {
                userServiceArgs = new Shizuku.UserServiceArgs(
                        new ComponentName(getPackageName(), UserService.class.getName()))
                        .daemon(false).processNameSuffix("m08").debuggable(false).version(5);
            }
            Shizuku.bindUserService(userServiceArgs, connection);
            userServiceBound = true;
            setStatus(StatusTone.PROGRESS, R.string.shizuku_connecting_title,
                    R.string.shizuku_connecting_message);
        } catch (Exception e) {
            binding = false;
            setRootButtonsEnabled(!rootActive);
            setStatus(StatusTone.ERROR, R.string.connection_failed_title, e.getMessage());
        }
    }

    /** 切断前の端末情報を無効にし、再接続できる表示へ戻す。 */
    private void handleServiceDisconnected() {
        service = null;
        binding = false;
        deviceInfoLoaded = false;
        hasCompatibleManager = false;
        lastStatus = "";
        setStatus(StatusTone.NEUTRAL, R.string.shizuku_disconnected_title,
                R.string.shizuku_disconnected_message);
        showWarningActions(false);
        setRootButtonsEnabled(!rootActive);
    }

    /** UserService 上で root 起動パイプラインを開始する。 */
    private void startOnService(boolean ignoreDeviceWarning) {
        if (isActivityUnavailable() || actionExecutor.isShutdown()) return;
        IUserService current = service;
        if (current == null) {
            setRootButtonsEnabled(!rootActive);
            continueButton.setEnabled(true);
            setStatus(StatusTone.NEUTRAL, R.string.shizuku_disconnected_title,
                    R.string.shizuku_disconnected_message);
            return;
        }
        setRootButtonsEnabled(false);
        continueButton.setEnabled(false);
        final String apkPath = getPackageCodePath();
        final boolean disableModules = selectedDisableModules;
        final String variant = selectedVariant;
        final boolean spoofedManager = selectedSpoofedManager;
        boolean submitted = submitTask(actionExecutor, () -> {
            try {
                String response = current.start(apkPath, disableModules, ignoreDeviceWarning,
                        variant, spoofedManager);
                postIfAlive(current, () -> {
                    if ("started".equals(response)) {
                        setStatus(StatusTone.PROGRESS, R.string.running_title,
                                R.string.running_slide_message);
                        requestPollNow();
                    } else {
                        setStatus(StatusTone.WARNING, R.string.start_rejected_title,
                                startResponse(response));
                        setRootButtonsEnabled(!rootActive);
                        continueButton.setEnabled(true);
                    }
                });
            } catch (Exception e) {
                postIfAlive(current, () -> {
                    setStatus(StatusTone.ERROR, R.string.start_failed_title, e.getMessage());
                    setRootButtonsEnabled(!rootActive);
                    continueButton.setEnabled(true);
                });
            }
        });
        if (!submitted && !isActivityUnavailable()) {
            setRootButtonsEnabled(!rootActive);
            continueButton.setEnabled(true);
        }
    }

    /** 端末不一致の警告状態を取りやめ、待機状態へ戻す。 */
    private void cancelWarning() {
        if (isActivityUnavailable() || actionExecutor.isShutdown()) return;
        IUserService current = service;
        if (current == null) {
            setStatus(StatusTone.NEUTRAL, R.string.shizuku_disconnected_title,
                    R.string.shizuku_disconnected_message);
            return;
        }
        submitTask(actionExecutor, () -> {
            try {
                current.cancelWarning();
                postIfAlive(current, () -> {
                    renderStatus("STATE=IDLE\n");
                    refreshInfo();
                });
            } catch (Exception e) {
                postIfAlive(current, () -> setStatus(StatusTone.ERROR,
                        R.string.warning_cancel_failed_title, e.getMessage()));
            }
        });
    }

    /** ポーリングで取得したサービス状態を画面へ反映する。 */
    private void renderStatus(String status) {
        if (status == null || status.equals(lastStatus)) return;
        lastStatus = status;
        logText.setText(status);
        if (status.startsWith("STATE=SUCCESS")) {
            rootActive = true;
            setStatus(StatusTone.SUCCESS, R.string.ksu_active_title, R.string.ksu_active_message);
            updateRootButtonActiveState(true);
            setRootButtonsEnabled(false);
            showWarningActions(false);
            refreshInfo();
        } else if (status.startsWith("STATE=WARNING")) {
            selectedDisableModules = status.contains("MODULE_MODE=disabled");
            selectedVariant = status.contains("ROOT_VARIANT=next7") ? "next7"
                    : status.contains("ROOT_VARIANT=next") ? "next" : "ksu";
            selectedSpoofedManager = status.contains("SPOOFED_MANAGER=true");
            setStatus(StatusTone.WARNING, R.string.device_mismatch_title,
                    R.string.device_mismatch_message);
            setRootButtonsEnabled(false);
            continueButton.setEnabled(true);
            showWarningActions(true);
        } else if (status.startsWith("STATE=FAILED")) {
            setStatus(StatusTone.ERROR, R.string.operation_failed_title,
                    R.string.operation_failed_message);
            setRootButtonsEnabled(false);
            showWarningActions(false);
        } else if (status.startsWith("STATE=RUNNING")) {
            setStatus(StatusTone.PROGRESS, R.string.running_title, R.string.running_wait_message);
            setRootButtonsEnabled(false);
            showWarningActions(false);
        } else if (status.startsWith("STATE=IDLE")) {
            setRootButtonsEnabled(!rootActive);
            showWarningActions(false);
        }
    }

    /** UserService から端末環境情報を取得し、カードと root 状態を更新する。 */
    private void refreshInfo() {
        if (isActivityUnavailable() || pollExecutor.isShutdown()) return;
        IUserService current = service;
        if (current == null || !infoInFlight.compareAndSet(false, true)) return;
        boolean submitted = submitTask(pollExecutor, () -> {
            try {
                String info = current.info();
                postIfAlive(current, () -> applyDeviceInfo(info));
            } catch (Exception ignored) {
                postIfAlive(current, () -> {
                    if (!deviceInfoLoaded && isStatusIdle()) {
                        setRootButtonsEnabled(!rootActive);
                    }
                });
            } finally {
                infoInFlight.set(false);
            }
        });
        if (!submitted) infoInFlight.set(false);
    }

    private boolean isStatusIdle() {
        return lastStatus.isEmpty() || lastStatus.startsWith("STATE=IDLE");
    }

    /** 取得した端末情報を構造化レイアウトとバッジに反映する。 */
    private void applyDeviceInfo(String info) {
        if (info == null || info.startsWith("info error:")
                || "?".equals(extractValue(info, "uid"))) {
            if (!rootActive && isStatusIdle()) setRootButtonsEnabled(true);
            return;
        }
        if (deviceInfoGroup.getVisibility() != View.VISIBLE) {
            TransitionManager.beginDelayedTransition(contentContainer);
            devicePlaceholder.setVisibility(View.GONE);
            deviceInfoGroup.setVisibility(View.VISIBLE);
        }
        patchValue.setText(extractValue(info, "patch"));
        shizukuValue.setText(getString(R.string.shizuku_uid_format, extractValue(info, "uid")));
        selinuxValue.setText(extractValue(info, "selinux"));
        kernelValue.setText(extractValue(info, "kernel"));
        ksuManagerValue.setText(managerLabel(extractValue(info, "ksu_manager"), ManagerInfo.KSU));
        String next5 = extractValue(info, "ksun_manager");
        String next7 = extractValue(info, "ksun7_manager");
        String next5Spoofed = extractValue(info, "ksun_spoofed_manager");
        String next7Spoofed = extractValue(info, "ksun7_spoofed_manager");
        String standardCode = extractValue(info, "ksun_standard_code");
        boolean spoofed5Ready = managerReady(next5Spoofed, ManagerInfo.NEXT);
        boolean spoofed7Ready = managerReady(next7Spoofed, ManagerInfo.NEXT7);
        boolean standard5Ready = ManagerInfo.NEXT.displayVersion().equals(next5);
        boolean standard7Ready = next7.startsWith("ready:");
        boolean ksuReady = managerReady(extractValue(info, "ksu_manager"), ManagerInfo.KSU);
        findViewById(R.id.nextChoice).setVisibility(standard5Ready ? View.VISIBLE : View.GONE);
        findViewById(R.id.nextSpoofedChoice).setVisibility(spoofed5Ready ? View.VISIBLE : View.GONE);
        findViewById(R.id.next7Choice).setVisibility(standard7Ready ? View.VISIBLE : View.GONE);
        findViewById(R.id.next7SpoofedChoice).setVisibility(spoofed7Ready ? View.VISIBLE : View.GONE);
        findViewById(R.id.ksuChoice).setVisibility(ksuReady ? View.VISIBLE : View.GONE);
        hasCompatibleManager = standard5Ready || spoofed5Ready || standard7Ready
                || spoofed7Ready || ksuReady;
        deviceInfoLoaded = true;
        managerEmptyView.setVisibility(hasCompatibleManager ? View.GONE : View.VISIBLE);
        if (!hasCompatibleManager) managerEmptyView.setText(R.string.manager_list_empty);
        if (standard7Ready) ((TextView) findViewById(R.id.next7Choice)).setText(
                getString(R.string.choice_next7_installed_detail, next7.substring(6)));
        if (spoofed7Ready) ((TextView) findViewById(R.id.next7SpoofedChoice)).setText(
                getString(R.string.choice_next7_spoofed_installed_detail,
                        next7Spoofed.substring("spoofed:".length())));
        String standardSummary = standard5Ready
                ? getString(R.string.manager_summary_uapi, 5, "33355")
                : standard7Ready
                ? getString(R.string.manager_summary_uapi, 7, standardCode)
                : "absent".equals(standardCode) ? getString(R.string.not_detected)
                : getString(R.string.manager_summary_other, standardCode);
        String spoofedSummary = spoofed5Ready && spoofed7Ready
                ? getString(R.string.manager_summary_uapi, 5, "33355") + ", "
                + getString(R.string.manager_summary_uapi, 7, codeFromStatus(next7Spoofed))
                : spoofed7Ready ? getString(R.string.manager_summary_uapi, 7,
                        codeFromStatus(next7Spoofed))
                : spoofed5Ready ? getString(R.string.manager_summary_uapi, 5, "33355")
                : getString(R.string.not_detected);
        nextManagerValue.setText(getString(R.string.manager_summary,
                standardSummary, spoofedSummary));
        String root = extractValue(info, "root");
        String activeManager = extractValue(info, "active_manager");
        int activeChoice = "next7_spoofed".equals(activeManager) ? R.id.next7SpoofedChoice
                : "next_spoofed".equals(activeManager) ? R.id.nextSpoofedChoice
                : "next7".equals(activeManager) ? R.id.next7Choice
                : "next".equals(activeManager) ? R.id.nextChoice : View.NO_ID;
        if ("active".equals(root) && isVisibleChoice(activeChoice)) {
            managerChoiceInitialized = true;
            variantGroup.check(activeChoice);
        } else if (!managerChoiceInitialized
                || !isVisibleChoice(variantGroup.getCheckedRadioButtonId())) {
            managerChoiceInitialized = true;
            if (standard7Ready)
                variantGroup.check(R.id.next7Choice);
            else if (spoofed7Ready) variantGroup.check(R.id.next7SpoofedChoice);
            else if (standard5Ready)
                variantGroup.check(R.id.nextChoice);
            else if (spoofed5Ready) variantGroup.check(R.id.nextSpoofedChoice);
            else if (ksuReady) variantGroup.check(R.id.ksuChoice);
            else variantGroup.clearCheck();
        }
        String susfs = extractValue(info, "susfs");
        susfsValue.setText("active".equals(susfs) ? R.string.module_detected
                : "absent".equals(susfs) ? R.string.not_detected : R.string.root_unknown);
        updateRootStateBadge(root);

        if ("active".equals(root)) {
            rootActive = true;
            if (isStatusIdle()) {
                setStatus(StatusTone.SUCCESS, R.string.ksu_active_title,
                        R.string.ksu_existing_message);
            }
            updateRootButtonActiveState(true);
            setRootButtonsEnabled(false);
        } else if ("absent".equals(root)) {
            rootActive = false;
            updateRootButtonActiveState(false);
            if (isStatusIdle()) {
                setStatus(StatusTone.READY, R.string.ready_title, R.string.ready_message);
                setRootButtonsEnabled(true);
            }
        } else if (!rootActive && isStatusIdle()) {
            setRootButtonsEnabled(true);
        }
    }

    private String managerLabel(String status, ManagerInfo manager) {
        if (manager == ManagerInfo.NEXT7 && status.startsWith("ready:"))
            return status.substring("ready:".length());
        if (manager == ManagerInfo.NEXT7 && status.startsWith("spoofed:"))
            return getString(R.string.manager_spoofed, status.substring("spoofed:".length()));
        if (manager.displayVersion().equals(status)) return status;
        if (manager != ManagerInfo.KSU
                && ("spoofed:" + manager.displayVersion()).equals(status)) {
            return getString(R.string.manager_spoofed, manager.displayVersion());
        }
        if (ManagerInfo.MISMATCH.equals(status)) {
            return getString(R.string.manager_mismatch, manager.displayVersion());
        }
        return getString("absent".equals(status) ? R.string.not_detected : R.string.root_unknown);
    }

    private static boolean managerReady(String status, ManagerInfo manager) {
        if (manager == ManagerInfo.NEXT7) return status.startsWith("ready:")
                || status.startsWith("spoofed:");
        return manager.displayVersion().equals(status)
                || ("spoofed:" + manager.displayVersion()).equals(status);
    }

    private static String codeFromStatus(String status) {
        int start = status.lastIndexOf('(');
        int end = status.lastIndexOf(')');
        return start >= 0 && end > start ? status.substring(start + 1, end) : "?";
    }

    /** KernelSU root 状態バッジの表示文言と配色を更新する。 */
    private void updateRootStateBadge(String root) {
        final int labelRes;
        final int bgAttr;
        final int fgAttr;
        if ("active".equals(root)) {
            labelRes = R.string.root_active;
            bgAttr = com.google.android.material.R.attr.colorPrimaryContainer;
            fgAttr = com.google.android.material.R.attr.colorOnPrimaryContainer;
        } else if ("absent".equals(root)) {
            labelRes = R.string.root_absent;
            bgAttr = com.google.android.material.R.attr.colorSurfaceContainerHighest;
            fgAttr = com.google.android.material.R.attr.colorOnSurfaceVariant;
        } else {
            labelRes = R.string.root_unknown;
            bgAttr = com.google.android.material.R.attr.colorSecondaryContainer;
            fgAttr = com.google.android.material.R.attr.colorOnSecondaryContainer;
        }
        rootStateBadge.setText(labelRes);
        rootStateBadge.setContentDescription(
                getString(R.string.label_root_state) + ": " + getString(labelRes));
        rootStateBadge.setBackgroundTintList(ColorStateList.valueOf(resolveColor(bgAttr)));
        rootStateBadge.setTextColor(resolveColor(fgAttr));
    }

    /** 通常 root ボタンのラベルとアイコンを動作状態に合わせて切り替える。 */
    private void updateRootButtonActiveState(boolean active) {
        if (active) {
            rootButton.setText(R.string.ksu_active_title);
            rootButton.setIconResource(R.drawable.ic_check_circle);
        } else {
            rootButton.setText(R.string.start_root);
            rootButton.setIconResource(R.drawable.ic_bolt);
        }
    }

    /** 下部アクションドックを通常操作と警告確認操作の間で切り替える。 */
    private void showWarningActions(boolean showWarning) {
        int warningVisibility = showWarning ? View.VISIBLE : View.GONE;
        int rootVisibility = showWarning ? View.GONE : View.VISIBLE;
        if (warningActionsGroup.getVisibility() == warningVisibility
                && rootActionsGroup.getVisibility() == rootVisibility) {
            return;
        }
        TransitionManager.beginDelayedTransition(actionDock);
        warningActionsGroup.setVisibility(warningVisibility);
        rootActionsGroup.setVisibility(rootVisibility);
    }

    /** ステータスカードの文言とトーンを更新する。 */
    private void setStatus(StatusTone tone, String title, String message) {
        applyStatusTone(tone);
        statusTitle.setText(title);
        statusMessage.setText(message == null ? "" : message);
    }

    private void setStatus(StatusTone tone, @StringRes int title, @StringRes int message) {
        setStatus(tone, getString(title), getString(message));
    }

    private void setStatus(StatusTone tone, @StringRes int title, String message) {
        setStatus(tone, getString(title), message);
    }

    /** 状態に応じた配色・アイコン・進捗バーをステータスカードへ適用する。 */
    private void applyStatusTone(StatusTone tone) {
        if (tone == currentTone) return;
        currentTone = tone;

        @AttrRes int containerAttr;
        @AttrRes int contentAttr;
        @DrawableRes int iconRes;
        boolean showProgress = false;

        switch (tone) {
            case READY:
                containerAttr = com.google.android.material.R.attr.colorSecondaryContainer;
                contentAttr = com.google.android.material.R.attr.colorOnSecondaryContainer;
                iconRes = R.drawable.ic_info;
                break;
            case PROGRESS:
                containerAttr = com.google.android.material.R.attr.colorPrimaryContainer;
                contentAttr = com.google.android.material.R.attr.colorOnPrimaryContainer;
                iconRes = R.drawable.ic_sync;
                showProgress = true;
                break;
            case SUCCESS:
                containerAttr = com.google.android.material.R.attr.colorPrimaryContainer;
                contentAttr = com.google.android.material.R.attr.colorOnPrimaryContainer;
                iconRes = R.drawable.ic_check_circle;
                break;
            case WARNING:
                containerAttr = com.google.android.material.R.attr.colorTertiaryContainer;
                contentAttr = com.google.android.material.R.attr.colorOnTertiaryContainer;
                iconRes = R.drawable.ic_warning;
                break;
            case ERROR:
                containerAttr = com.google.android.material.R.attr.colorErrorContainer;
                contentAttr = com.google.android.material.R.attr.colorOnErrorContainer;
                iconRes = R.drawable.ic_error;
                break;
            case NEUTRAL:
            default:
                containerAttr = com.google.android.material.R.attr.colorSurfaceContainerHigh;
                contentAttr = com.google.android.material.R.attr.colorOnSurface;
                iconRes = R.drawable.ic_info;
                break;
        }

        int containerColor = resolveColor(containerAttr);
        int contentColor = resolveColor(contentAttr);

        TransitionManager.beginDelayedTransition(statusCard);
        statusCard.setCardBackgroundColor(containerColor);
        statusIcon.setImageResource(iconRes);
        statusIcon.setImageTintList(ColorStateList.valueOf(contentColor));
        statusLabel.setTextColor(contentColor);
        statusTitle.setTextColor(contentColor);
        statusMessage.setTextColor(contentColor);
        statusProgress.setIndicatorColor(contentColor);
        statusProgress.setVisibility(showProgress ? View.VISIBLE : View.GONE);
    }

    /** 待機中のポーリングを前倒しして即座に状態を確認する。 */
    private void requestPollNow() {
        if (!pollingActive || isActivityUnavailable()) return;
        mainHandler.removeCallbacks(pollTask);
        mainHandler.post(pollTask);
    }

    /** 画面と処理開始時の接続がともに有効な場合だけ、結果を画面へ反映する。 */
    private void postIfAlive(IUserService current, Runnable task) {
        mainHandler.post(() -> {
            if (!isActivityUnavailable() && service == current) task.run();
        });
    }

    private boolean isActivityUnavailable() {
        return isFinishing() || isDestroyed();
    }

    private int resolveColor(@AttrRes int attrRes) {
        return MaterialColors.getColor(statusCard, attrRes);
    }

    /** key=value 形式の複数行テキストから指定キーの値を取り出す。 */
    private static String extractValue(String raw, String key) {
        if (raw == null) return "?";
        String prefix = key + "=";
        int start = 0;
        int length = raw.length();
        while (start <= length) {
            int end = raw.indexOf('\n', start);
            if (end < 0) end = length;
            if (raw.regionMatches(start, prefix, 0, prefix.length())) {
                return raw.substring(start + prefix.length(), end);
            }
            start = end + 1;
        }
        return "?";
    }

    private String startResponse(String response) {
        if (response == null) return "";
        ManagerInfo manager = "next7".equals(selectedVariant) ? ManagerInfo.NEXT7
                : "next".equals(selectedVariant) ? ManagerInfo.NEXT : ManagerInfo.KSU;
        String name = getString(manager == ManagerInfo.NEXT7 ? R.string.choice_next7
                : manager == ManagerInfo.NEXT ? R.string.choice_next5 : R.string.choice_ksu);
        if (selectedSpoofedManager) name += getString(R.string.spoofed_choice_suffix);
        if (response.equals("manager_absent")) {
            return getString(R.string.manager_not_installed, name, manager.displayVersion());
        }
        if (response.startsWith("manager_wrong_version|")) {
            String[] parts = response.split("\\|", 3);
            if (parts.length == 3) {
                try {
                    return getString(R.string.manager_wrong_version, name, manager.displayVersion(),
                            parts[1], Long.parseLong(parts[2]));
                } catch (NumberFormatException ignored) { }
            }
        }
        if (response.startsWith("manager_check_failed|")) {
            return getString(R.string.manager_check_failed, name,
                    response.substring("manager_check_failed|".length()));
        }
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
        boolean canClickRoot = enabled && (!deviceInfoLoaded || hasCompatibleManager);
        rootButton.setEnabled(canClickRoot);
        safeRootButton.setEnabled(canClickRoot);
        variantGroup.setEnabled(enabled);
        for (int i = 0; i < variantGroup.getChildCount(); i++)
            variantGroup.getChildAt(i).setEnabled(enabled
                    && variantGroup.getChildAt(i).getVisibility() == View.VISIBLE);
    }

    /** 画面の破棄とタスクの登録が重なった場合も、登録できなければ false を返す。 */
    private boolean submitTask(ExecutorService executor, Runnable task) {
        if (isActivityUnavailable() || executor.isShutdown()) return false;
        try {
            executor.execute(task);
            return true;
        } catch (RejectedExecutionException ignored) {
            return false;
        }
    }

    private static ExecutorService createSingleExecutor(String threadName) {
        return Executors.newSingleThreadExecutor(runnable -> {
            Thread thread = new Thread(runnable, threadName);
            thread.setDaemon(true);
            return thread;
        });
    }
}
