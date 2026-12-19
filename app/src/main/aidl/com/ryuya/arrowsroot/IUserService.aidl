package com.ryuya.arrowsroot;

interface IUserService {
    void destroy() = 16777114;
    void exit() = 1;
    String start(String apkPath, boolean disableModules, boolean ignoreDeviceWarning, String variant, boolean enableSusfs, boolean spoofedManager) = 2;
    String status() = 3;
    String info() = 4;
    void cancelWarning() = 5;
}
